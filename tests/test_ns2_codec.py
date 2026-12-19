"""Real libvpx decoding through both SDK ABIs, including the Splatoon crash path."""
import pathlib
import platform
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64',
                     'native Apple ARM64 required')
class Ns2Codec(unittest.TestCase):
    def test_sdk20_and_sdk21_video_lifecycle(self):
        prefix = pathlib.Path(subprocess.check_output(
            [sys.executable, str(ROOT / 'tools/deps'), 'prefix', 'libvpx'], text=True).strip())
        with tempfile.TemporaryDirectory() as directory:
            exe = pathlib.Path(directory) / 'codec-probe'
            build = subprocess.run([
                'xcrun', 'clang', '-std=c11', '-O2', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address', '-I' + str(prefix / 'include'),
                str(ROOT / 'games/totk/tests/ns2_codec/probe.c'),
                str(prefix / 'lib/libvpx.a'), '-o', str(exe),
            ], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('8 SDK 20/21 VP8/VP9 decoder lifecycles passed', result.stdout)


if __name__ == '__main__':
    unittest.main()
