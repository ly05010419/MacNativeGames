"""Native code probes use synthetic data, the shared implementation and the port's switches."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

GAME = Path(__file__).resolve().parents[1]
NVN = 'third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'requires the macOS SDK')
class Native(unittest.TestCase):
    def compile(self, *args):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        program = Path(folder.name) / 'test'
        subprocess.run(['xcrun', 'clang', '-std=gnu11', '-DGAME_JAMBOREE=1', '-DGAME_AOCX=1',
                        *args, '-o', program], cwd=GAME, check=True)
        return program

    def test_reverb_create_update_and_invalid_mode(self):
        program = self.compile('-Iruntime', 'tests/audio.c', 'runtime/audio_effects.c')
        subprocess.run([program], check=True)
        bad = subprocess.run([program, 'invalid'], capture_output=True, text=True)
        self.assertEqual(bad.returncode, 2)
        self.assertIn('reverb parameters', bad.stderr)

    def test_reflection_and_vertex_buffer_writes(self):
        program = self.compile('-fobjc-arc', '-I' + NVN, 'tests/graphics.m', NVN + '/nvn_refl.m',
                               '-framework', 'Foundation', '-framework', 'Metal')
        rc = subprocess.run([program]).returncode
        if rc == 77:
            self.skipTest('no Metal device available for the draw')
        self.assertEqual(rc, 0)

    def test_hdr_mips_packed_float_and_srgb_subrectangle(self):
        program = self.compile('-fobjc-arc', '-I' + NVN, 'tests/downsample.m',
                               '-framework', 'Foundation', '-framework', 'Metal')
        rc = subprocess.run([program]).returncode
        if rc == 77:
            self.skipTest('no Metal device available for filtering')
        self.assertEqual(rc, 0)
