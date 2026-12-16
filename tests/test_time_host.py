"""The host's nn::time clocks that the SDK's libc reads (games/totk/runtime/time_host.c), compiled without game files."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin', 'time_host.c uses the Mac clocks')
class TimeHost(unittest.TestCase):
    def test_timespec_clocks_follow_the_user_clock(self):
        """Once nntimeStartup has run, the SDK's clock_gettime(CLOCK_REALTIME), time() and gettimeofday() read the user
        system clock as a timespec. The SDK's own GetStandardUserSystemClockCurrentTimespec answers 0x74 while the host
        replaces nn::time::Initialize, and clock_gettime then left the timespec unwritten: Tears of the Kingdom NS2's porter
        NRO aborted on its nanoseconds (2026-12-10). The host's two timespec clocks give the user clock's second."""
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required for the native time regression')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'test-time-host'
            build = subprocess.run(
                [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                 str(ROOT / 'tests/test_time_host.c'), '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            for offset in (None, '86400'):
                env = {k: v for k, v in os.environ.items() if k != 'TOTK_TIME_OFFSET'}
                if offset:
                    env['TOTK_TIME_OFFSET'] = offset
                result = subprocess.run([str(executable)], capture_output=True, text=True, env=env)
                self.assertEqual(result.returncode, 0, f'TOTK_TIME_OFFSET={offset}: ' + result.stdout + result.stderr)
                self.assertIn('12 time host cases', result.stdout)


if __name__ == '__main__':
    unittest.main()
