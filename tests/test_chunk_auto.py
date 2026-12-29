"""The draws-per-chunk default (nvn_chunk_auto.h): large only for a game that holds a 60 fps lock without generated frames."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


def default(defines, target, sdk):
    root = subprocess.run(['xcrun', '--sdk', sdk, '--show-sdk-path'], capture_output=True, text=True)
    if root.returncode: return None
    r = subprocess.run(['xcrun', 'clang', '-E', '-x', 'c', '-target', target, '-isysroot', root.stdout.strip(), *defines, f'-I{NVN}', '-'],
                       input='#include "nvn_chunk_auto.h"\nint value = CHUNK_AUTO_DEFAULT;\n', capture_output=True, text=True)
    if r.returncode: raise AssertionError(r.stderr[-2000:])
    return int(re.search(r'int value = (\d+);', r.stdout).group(1))


@unittest.skipUnless(sys.platform == 'darwin', 'Apple toolchain')
class ChunkAuto(unittest.TestCase):
    def test_rule(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'probe'
            subprocess.run(['xcrun', 'clang', '-Wall', '-Werror', '-fsanitize=undefined', f'-I{NVN}', str(ROOT / 'tests/chunk_auto_probe.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'))

    def test_only_ocarina_of_time_on_the_mac(self):
        mac = 'arm64-apple-macos26'
        self.assertEqual(default(['-DGAME_OOT=1', '-DGAME_NS2=1'], mac, 'macosx'), 1)
        for cfg in ([], ['-DTOTK_GAME_V143=1'], ['-DGAME_BOTW=1'], ['-DGAME_POKOPIA=1', '-DGAME_NS2=1']):
            self.assertEqual(default(cfg, mac, 'macosx'), 0, cfg)
        ios = default(['-DGAME_OOT=1', '-DGAME_NS2=1'], 'arm64-apple-ios26', 'iphoneos')
        if ios is not None: self.assertEqual(ios, 0)

    def test_a_chosen_size_wins(self):
        src = (NVN / 'nvn_mtl.m').read_text(errors='replace')
        self.assertIn('if (!from_env && size < 0 && first < 0 &&', src)

    def test_a_covered_window_is_not_judged(self):
        src = (NVN / 'nvn_mtl.m').read_text(errors='replace')
        self.assertIn('!mfx_requested() && runtime_front_window_visible() != 0, cf', src)


if __name__ == '__main__':
    unittest.main()
