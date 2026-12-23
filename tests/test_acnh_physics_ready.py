"""Animal Crossing's workers take the physics system only once it is whole (games/acnh/runtime/acnh_physics_ready.h; website
crash reports 1441 and 1444, 2026-12-23): the six words are run on this Mac (tests/acnh_physics_ready.c), and as shipped they
must stop the process, or the test shows nothing. The game itself is checked by running it."""
import platform
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'games/acnh/runtime'


class AcnhPhysicsReady(unittest.TestCase):
    @unittest.skipUnless(platform.machine() == 'arm64' and shutil.which('cc'), 'needs an Apple silicon Mac and a C compiler')
    def test_a_worker_woken_before_the_system_is_whole(self):
        with tempfile.TemporaryDirectory() as directory:
            program = Path(directory) / 'ready'
            built = subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', f'-I{RUNTIME}',
                                    str(ROOT / 'tests/acnh_physics_ready.c'), '-o', str(program)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(program)], capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('acnh physics ready ok', ran.stdout)

    def test_the_runtime_applies_it_to_3_0_3(self):
        text = (RUNTIME / 'game_patches.c').read_text(encoding='utf-8')
        self.assertIn('#include "acnh_physics_ready.h"', text)
        body = text[text.index('    acnh_aspect_install(m);\n'):]
        self.assertIn('acnh_physics_install(m);', body[:body.index('#endif')])


if __name__ == '__main__':
    unittest.main()
