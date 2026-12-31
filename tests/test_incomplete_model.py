"""Tears of the Kingdom 1.4.3: a mod's model whose materials ask for a shader or a texture that is not there no longer ends
the game (patch_incomplete_model): a shape without a shader program is not drawn, and a texture its material does not name
is left out of the list the draw goes through. 16 crash reports at main+0xbb15c, +0xbb6cc and +0xbb6d4, all with mods. tests/test_incomplete_model.c runs the game's own words around the two changes. No game file is needed."""
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'games/totk/runtime'


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'runs the game\'s own instructions')
class IncompleteModel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required')
        cls.directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.directory.cleanup)
        cls.program = str(Path(cls.directory.name) / 'model')
        built = subprocess.run(
            [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations', '-Wno-unused-function',
             '-Wno-unused-variable', '-DTOTK_GAME_V143=1', '-I' + str(RUNTIME),
             '-I' + str(ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'), str(ROOT / 'tests/test_incomplete_model.c'),
             '-Wl,-dead_strip', '-o', cls.program], capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stderr[-3000:])

    def run_mode(self, mode):
        return subprocess.run([self.program, mode], capture_output=True, text=True, timeout=60)

    FAULTS = ('a shape without a program is drawn', 'a texture that is not there is listed')

    def test_as_shipped_both_faults_are_there(self):
        """The faults themselves, so that the test is seen to notice them."""
        result = self.run_mode('shipped')
        self.assertEqual(result.returncode, 0, result.stdout)
        for fault in self.FAULTS:
            self.assertIn(fault, result.stdout)

    def test_patched_neither_is_and_a_whole_model_is_set_up_as_before(self):
        result = self.run_mode('patched')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; patched', result.stdout)
        for fault in self.FAULTS:
            self.assertNotIn(fault, result.stdout)

    def test_code_that_differs_is_refused(self):
        for mode in [f'mismatch-{n}' for n in range(6)] + ['space']:
            with self.subTest(mode):
                result = self.run_mode(mode)
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertRegex(result.stdout, 'runtime_fail: .*incomplete.model')

    def test_the_start_applies_it_and_so_does_the_export(self):
        text = (RUNTIME / 'game_patches_v143.c').read_text()
        start = text[text.index('void runtime_game_patches('):]
        self.assertIn('patch_incomplete_model(m);', start[:start.index('\n}\n')])
        body = text[text.index('static void patch_incomplete_model('):]
        self.assertNotIn('TOTK_EXPORT_IOS', body[:body.index('\n}\n')])


if __name__ == '__main__':
    unittest.main()
