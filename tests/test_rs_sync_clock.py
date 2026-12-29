"""Compile the production join and FIFO as plain C with deterministic wakes and time."""
from pathlib import Path
import subprocess
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'


class RenderStreamClock(unittest.TestCase):
    def test_join(self):
        source = (NVN / 'nvn_render_stream.h').read_text()
        start = source.index('static void rs_sync(void) {')
        end = source.index('\n}', start) + 2
        with tempfile.TemporaryDirectory() as tmp:
            join = Path(tmp) / 'rs_sync.inc'
            join.write_text(source[start:end])
            program = Path(tmp) / 'rs_sync_clock'
            subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-I', NVN, '-I', tmp, Path(__file__).with_name('rs_sync_clock.c'),
                            '-o', program], check=True)
            subprocess.run([program], check=True, timeout=10)


if __name__ == '__main__':
    unittest.main()
