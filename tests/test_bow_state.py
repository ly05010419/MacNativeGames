"""The DualSense bow trigger's reader (games/totk/runtime/bow_state.h -> shared/runtime/bow_state.h), on a fake guest
memory (test_bow_state.c): Breath of the Wild 1.9.0, Tears of the Kingdom 1.4.3 and the Nintendo Switch 2 Edition
(GAME_TOTK2, 2026-12-12). The Edition is 1.4.3's code built again: the same eleven scene reads take its slot
main+0x3c28300 (1.4.3 main+0x3add238), and its scene getter returns module+0x2b0 where 1.4.3's returns +0x1e8. Run
b2-bow (TOTK_BOW_PROBE=1, ZR held 2.5 s three times, then the map) read drawn exactly while ZR was held ("bow drawn 3
times, longest 2.6 s") and paused with the map open. Also checks that the Edition's runtime takes this reader."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'games/totk/runtime'


def code(path):
    return re.sub(r'/\*.*?\*/', '', path.read_text(), flags=re.S)


@unittest.skipUnless(sys.platform == 'darwin', 'the runtime builds on macOS')
class BowState(unittest.TestCase):
    def test_reader(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'test-bow-state'
            build = subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', str(ROOT / 'tests/test_bow_state.c'),
                                    '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('all checks passed', run.stdout)


class Tk2BowWiring(unittest.TestCase):
    def test_edition_offsets(self):
        text = code(RUNTIME / 'bow_state.h')
        self.assertRegex(text, r'TOTK2_SCENE_SLOT\s*=\s*0x3c28300\b')
        self.assertRegex(text, r'TOTK2_SCENE\s*=\s*0x2b0\b')
        self.assertRegex(text, r'TOTK2_ACTOR_NAME\s*=\s*0x218\b')

    def test_edition_reads_its_own_chain(self):
        text = code(RUNTIME / 'feedback_game.h')
        self.assertIn('defined(GAME_TOTK2)', text.split('#define BOW_STATE_SUPPORTED 1')[0])
        branch = text.split('#elif defined(GAME_TOTK2)')[1].split('#else')[0]
        self.assertIn('if (!runtime_save_opened()) return BOW_UNKNOWN;', branch)
        self.assertIn('bow_state_totk_at(main_base, TOTK2_SCENE_SLOT, TOTK2_SCENE, TOTK2_ACTOR_NAME', branch)

    def test_probe_is_off_by_default(self):
        text = code(RUNTIME / 'feedback_game.h')
        self.assertIn('getenv("TOTK_BOW_PROBE") && bow_state_supported()', text)


class Bw2BowWiring(unittest.TestCase):
    def test_botw2_offsets(self):
        text = code(RUNTIME / 'bow_state.h')
        self.assertRegex(text, r'BOTW2_DRAW_SLOT\s*=\s*0x1f1f4d0\b')
        self.assertRegex(text, r'BOTW2_DRAW_VTABLE\s*=\s*0x1dc0220\b')
        self.assertRegex(text, r'BOTW2_DRAW_TIMER\s*=\s*0xa0\b')
        self.assertRegex(text, r'BOTW2_PLAYER_INFO_SLOT\s*=\s*0x1efd308\b')
        self.assertRegex(text, r'BOTW2_PLAYER_INFO_VTABLE\s*=\s*0x1d90670\b')
        self.assertRegex(text, r'BOTW2_PLAYER_VTABLE\s*=\s*0x1d90698\b')

    def test_botw2_reads_its_own_chain(self):
        text = code(RUNTIME / 'feedback_game.h')
        self.assertIn('defined(GAME_BOTW2)', text.split('#define BOW_STATE_SUPPORTED 1')[0])
        branch = text.split('#elif defined(GAME_BOTW2)')[1].split('#elif')[0]
        self.assertIn('bow_state_botw2(main_base, bow_read)', branch)
        self.assertIn('== KERN_SUCCESS && got == size', text)

    def test_botw2_range_and_stability_checks(self):
        text = code(RUNTIME / 'bow_state.h')
        fn = text.split('bow_state_botw2(')[1].split('\n}\n')[0]
        self.assertIn('progress < 0.0f || progress > 1.0f', fn)
        self.assertIn('info2 != info', fn)
        self.assertIn('player2 != player', fn)
        self.assertIn('ui2 != ui', fn)


if __name__ == '__main__':
    unittest.main()
