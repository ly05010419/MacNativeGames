"""The reflection parser checks a translated shader's unfilled driver-segment words against the words the replay fills
(games/totk nvn_refl.h nvn_drv_word_filled), not against the translator's older copy of that table. Compiled without
game files, once as a Switch 2 game (GAME_NS2) and once as a Switch 1 game; tests/refl_driver_words_probe.m has the cases.
Vertex c0+0x644 (the draw's base instance) is filled since 2026-12-11, and drv_reads that list it set drv_binst.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'Objective-C and the Metal headers: macOS')
class ReflectionDriverWords(unittest.TestCase):
    def run_probe(self, defines, expected):
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'refl-driver-words'
            build = subprocess.run(
                ['xcrun', 'clang', '-std=gnu11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                 '-Wno-unused-function', f'-I{NVN}', f'-I{NVN / "include"}', *defines,
                 str(ROOT / 'tests/refl_driver_words_probe.m'), str(NVN / 'nvn_refl.m'),
                 '-framework', 'Foundation', '-framework', 'Metal', '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn(expected, result.stdout)

    def test_switch_2_compute_counts_are_filled(self):
        """Tears of the Kingdom NS2 stopped at its first dispatch of compute shader f841011d, which reads the dispatch's
        x count at c0+0x4 (2026-12-10): the replay fills it, the translator's copy of the table said it did not."""
        self.run_probe(['-DGAME_NS2=1'], '29 reflection driver-word cases (NVN2)')

    def test_switch_1_keeps_the_translators_verdict_for_unknown_words(self):
        self.run_probe([], '26 reflection driver-word cases (NVN)')


if __name__ == '__main__':
    unittest.main()
