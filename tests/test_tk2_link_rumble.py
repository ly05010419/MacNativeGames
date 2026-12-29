"""Link moves and enemy shield rumble (games/totk/runtime/link_moves.h, foes.h, feedback_game.h) on Tears of the Kingdom
Nintendo Switch 2 Edition (GAME_TOTK2) and 1.4.3 (TOTK_GAME_V143).

Cross-verified between NS1 1.4.3 and NS2 1.4.3 main ELFs:
- GameActor vtable (FOE_ACTOR_CLASS): 0x3633078 (v143) -> 0x3776860 (tk2)
- ASComponent vtable (MOVE_ANIMATION_VTABLE): 0x3947c00 (v143) -> 0x3a8cd40 (tk2)
- as::Controller vtable (MOVE_PLAYER_VTABLE): 0x3923f00 (v143) -> 0x3a69008 (tk2)
- Actor/animation struct offsets (+0x218, +0x2b4, +0x228, +0x40, +0x70, +0x58, +0xf0, +0xbac, +0xbb0, +0x164, +0x168)
  and AS/Player.root.asb.zs are identical between NS1 1.4.3 and NS2 1.4.3.
No game content, no controller required."""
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


class Tk2LinkRumbleWiring(unittest.TestCase):
    def test_link_moves_offsets(self):
        text = code(RUNTIME / 'link_moves.h')
        self.assertRegex(text, r'#if defined\(GAME_TOTK2\)')
        tk2 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[0]
        v143 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[1].split('#endif')[0]
        self.assertIn('MOVE_ANIMATION_VTABLE = 0x3a8cd40', tk2)
        self.assertIn('MOVE_PLAYER_VTABLE = 0x3a69008', tk2)
        self.assertIn('MOVE_ANIMATION_VTABLE = 0x3947c00', v143)
        self.assertIn('MOVE_PLAYER_VTABLE = 0x3923f00', v143)

    def test_foes_guard_and_offsets(self):
        text = code(RUNTIME / 'foes.h')
        self.assertIn('#if !TARGET_OS_IPHONE && (defined(TOTK_GAME_V143) || defined(GAME_TOTK2))', text)
        tk2 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[0]
        v143 = text.split('#if defined(GAME_TOTK2)')[1].split('#else')[1].split('#endif')[0]
        self.assertIn('FOE_ACTOR_CLASS = 0x3776860', tk2)
        self.assertIn('FOE_ACTOR_NAME = TOTK2_ACTOR_NAME', tk2)
        self.assertIn('FOE_ACTOR_POS = 0x2b4', tk2)
        self.assertIn('FOE_ACTOR_CLASS = 0x3633078', v143)
        self.assertIn('ALIAS_START', text)
        self.assertIn('if (whole && found && foes_hi) last = -100;', text)

    def test_feedback_game_enables_moves_for_tk2(self):
        text = code(RUNTIME / 'feedback_game.h')
        avail = text.split('int runtime_moves_available(void) {')[1].split('}')[0]
        self.assertIn('defined(TOTK_GAME_V143) || defined(GAME_TOTK2)', avail)
        self.assertIn('static BowTotkCache bowPlayer;', text)
        tk2_bow = text.split('#elif defined(GAME_TOTK2)')[1].split('#else')[0]
        self.assertIn('&bowPlayer', tk2_bow)
        self.assertIn('runtime_save_opened()', tk2_bow)
        self.assertIn('if (bow == BOW_UNKNOWN || (hitAt && runtime_now_ns() - hitAt > 80000000ull)) hitAt = 0;', text)
        self.assertIn('moves_look(state);', text.split('#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)')[-1])


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'needs macOS and Xcode command line tools')
class Tk2LinkRumbleProbes(unittest.TestCase):
    def _run_c_test(self, src, expected, *defines):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'probe'
            cmd = ['xcrun', 'clang', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
                   '-I' + str(RUNTIME), *defines, str(ROOT / src), '-lm', '-o', str(exe)]
            build = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn(expected, run.stdout)

    def test_link_moves_v143(self):
        self._run_c_test('tests/test_link_moves.c', 'link_moves: ok', '-DTOTK_GAME_V143=1')

    def test_link_moves_tk2(self):
        self._run_c_test('tests/test_link_moves.c', 'link_moves: ok', '-DGAME_TOTK2=1', '-DGAME_NS2=1')

    def test_foes_probe_v143(self):
        self._run_c_test('tests/foes_probe.c', 'foes_probe: ok', '-DTOTK_GAME_V143=1')

    def test_foes_probe_tk2(self):
        self._run_c_test('tests/foes_probe.c', 'foes_probe: ok', '-DGAME_TOTK2=1', '-DGAME_NS2=1')


if __name__ == '__main__':
    unittest.main()
