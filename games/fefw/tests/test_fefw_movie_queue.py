"""Exercise the FEFW AV1 queue with simulated guest events and no game data."""
import platform
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
GAME = ROOT / 'games/fefw'


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'Apple silicon runtime')
class MovieQueueTest(unittest.TestCase):
    def test_pacing(self):
        dav = Path(subprocess.check_output(
            [sys.executable, 'tools/deps', 'prefix', 'dav1d'], cwd=ROOT, text=True).strip())
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'movie_queue'
            subprocess.run([
                'xcrun', 'clang', '-O2', '-fvisibility=hidden', '-Wl,-dead_strip',
                '-DGAME_NS2', '-DGAME_FEFW', f'-I{GAME}/runtime',
                f'-I{GAME}/third_party/d2r_gfx/gfx/nvn/include', f'-I{dav}/include',
                GAME / 'tests/fefw_movie_queue.c', dav / 'lib/libdav1d.a',
                '-framework', 'VideoToolbox', '-framework', 'CoreMedia',
                '-framework', 'CoreVideo', '-framework', 'CoreFoundation', '-o', exe,
            ], cwd=ROOT, check=True)
            subprocess.run([exe], check=True, timeout=10)


if __name__ == '__main__':
    unittest.main()
