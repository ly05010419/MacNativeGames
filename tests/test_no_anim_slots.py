"""Tears of the Kingdom 1.4.3: a model without materials has no animation slots, and the search for an animation by name
then answers "not found" (patch_no_anim_slots). As the game ships it the search answers with a slot number, and the reader
takes the first entry of a table that is not there: 21 crash reports at main+0x577d34 and +0x577cd4, all with a mod's
emptied model. tests/test_no_anim_slots.c runs the game's own words around the change. No game file is needed."""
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
class NoAnimationSlots(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required')
        cls.directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.directory.cleanup)
        cls.program = str(Path(cls.directory.name) / 'slots')
        built = subprocess.run(
            [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations', '-Wno-unused-function',
             '-Wno-unused-variable', '-DTOTK_GAME_V143=1', '-I' + str(RUNTIME),
             '-I' + str(ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'), str(ROOT / 'tests/test_no_anim_slots.c'),
             '-Wl,-dead_strip', '-o', cls.program], capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stderr[-3000:])

    def run_mode(self, mode):
        return subprocess.run([self.program, mode], capture_output=True, text=True, timeout=60)

    def test_as_shipped_a_model_without_slots_gets_one(self):
        """The fault itself, so that the test is seen to notice it."""
        result = self.run_mode('shipped')
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn('an answer without a slot', result.stdout)

    def test_patched_it_gets_none_and_every_other_model_the_same_answer(self):
        result = self.run_mode('patched')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; patched', result.stdout)
        self.assertNotIn('an answer without a slot', result.stdout)

    def test_code_that_differs_is_refused(self):
        for mode in [f'mismatch-{n}' for n in range(5)] + ['space']:
            with self.subTest(mode):
                result = self.run_mode(mode)
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertRegex(result.stdout, 'runtime_fail: .*animation.slot')

    def test_the_start_applies_it_and_so_does_the_export(self):
        text = (RUNTIME / 'game_patches_v143.c').read_text()
        start = text[text.index('void runtime_game_patches('):]
        self.assertIn('patch_no_anim_slots(m);', start[:start.index('\n}\n')])
        body = text[text.index('static void patch_no_anim_slots('):]
        self.assertNotIn('TOTK_EXPORT_IOS', body[:body.index('\n}\n')])


if __name__ == '__main__':
    unittest.main()
