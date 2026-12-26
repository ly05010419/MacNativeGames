"""Breath of the Wild 1.9.0 and Ocarina of Time on the Mac: the motion of a Divine Beast's rooms (a second camera, Breath
of the Wild only) and of what moves on its own,
for frame interpolation and edge smoothing (totk_moving.h). The kernels run on the GPU on synthetic depth
(tests/moving_probe.m), next to the ones every other game keeps."""
import ast
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GFX = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


def mfx_source():
    """The MSL of mfx_mv as totk_mfx.m holds it: its string literals joined."""
    text = (GFX / 'totk_mfx.m').read_text()
    block = text[text.index('static const char *src ='):]
    block = block[:block.index('MTLCompileOptions')]
    return ''.join(ast.literal_eval(m) for line in block.splitlines() if not line.strip().startswith('//')
                   for m in re.findall(r'"(?:[^"\\]|\\.)*"', line))


class Scope(unittest.TestCase):
    def test_only_botw_190_and_oot_on_the_mac(self):
        guard = '#if (defined(GAME_BOTW190) || defined(GAME_OOT)) && !TARGET_OS_IPHONE\n#define %s 1'
        for name, macro in (('nvn_mtl.m', 'MOVING_MOTION'), ('totk_mfx.m', 'MFX_MOVING'), ('totk_taa.m', 'TAA_MOVING')):
            self.assertIn(guard % macro, (GFX / name).read_text(), name)

    def test_nothing_is_read_while_both_are_off(self):
        text = (GFX / 'totk_moving_cam.inc').read_text()
        self.assertIn('if (g_mcam_done || !(mfx_enabled() || taa_active())) { g_mcam_in = 0; return; }', text)


    def test_oot_matrices_are_put_into_the_world(self):
        """Ocarina of Time's palettes are in the model's offset space: without vertex uniform 1's words 16-18 a walking
        model whose offset moves would look still, and one step would not fit the camera's world."""
        text = (GFX / 'totk_moving_obj.inc').read_text()
        self.assertIn('pend_materialize(S.ubo[0][1].addr + 64, (uint8_t *)off, sizeof off, 0);\n    f[3] += off[0]; f[7] += off[1]; f[11] += off[2];', text)

    def test_oot_objects_are_ready_before_edge_smoothing(self):
        """Its scene has no last G-buffer pass to end on, so the objects are handed over right before each reader."""
        text = (GFX / 'nvn_mtl.m').read_text()
        for reader in ('taa_out = taa_encode(g_cb, src);', 'if (!tup_encode(g_cb, color, cw, ch, dst,'):
            before = text[:text.index(reader)].rstrip()
            self.assertTrue(before.endswith("#endif"), reader)
            self.assertIn('#if defined(MOVING_MOTION) && defined(GAME_OOT)\n', before[-220:], reader)
            self.assertIn('mcam_finish();', before[-220:], reader)


@unittest.skipUnless(sys.platform == 'darwin', 'Metal runs on macOS')
class Probe(unittest.TestCase):
    def test_probe(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        with tempfile.TemporaryDirectory() as directory:
            executable, source = Path(directory) / 'moving', Path(directory) / 'mfx_mv.metal'
            source.write_text(mfx_source())
            build = subprocess.run([compiler, '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-I' + str(GFX), str(ROOT / 'tests/moving_probe.m'),
                                    '-framework', 'Foundation', '-framework', 'Metal', '-o', str(executable)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable), str(source)], capture_output=True, text=True, timeout=60)
            if run.returncode == 77:
                self.skipTest('no Metal device')
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.count(' ok '), 18, run.stdout)


if __name__ == '__main__':
    unittest.main()
