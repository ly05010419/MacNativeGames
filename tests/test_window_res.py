"""自适应窗口分辨率 (user 2026-12-08: "添加一个新的 可以打开和关闭 叫自适应窗口分辨率", "画面跟着窗口大小渲染"): the Display
page's switch on Tears of the Kingdom and Breath of the Wild (games/totk/runtime/settings_game.h, runtime_output_canvas_set in
game_patches*.c), run on the production panel (tests/settings_panel_probe.m window-res)."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GFX = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'Mac source probe')
class WindowRes(unittest.TestCase):
    def test_switch(self):
        """On: the canvas is the window's 16:9 size (at most the swapchain), MetalFX off, Resolution greyed, a resize
        applied once the window stays put; off: the saved pick; a start with it on: the window's canvas."""
        # Breath of the Wild 1.9.0's canvas is fixed at 1080p in this probe (settings_output_fixture.c), so not here.
        versions = {'base': [], 'v143': ['-DTOTK_GAME_V143=1'], 'botw160': ['-DGAME_BOTW160=1', '-DGAME_BOTW=1']}
        with tempfile.TemporaryDirectory() as directory:
            for version, flags in versions.items():
                with self.subTest(version=version):
                    executable = Path(directory) / version
                    command = ['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                               '-Wno-deprecated-declarations', '-I' + str(GFX / 'include'),
                               '-Wl,-undefined,dynamic_lookup', '-Wl,-dead_strip',
                               str(ROOT / 'tests/settings_panel_probe.m'),
                               str(ROOT / 'games/totk/runtime/input_prompts.m'),
                               '-framework', 'CoreText', '-framework', 'CoreGraphics',
                               str(ROOT / 'tests/settings_output_fixture.c'),
                               str(GFX / 'totk_mfx.m'), str(GFX / 'totk_mfx_up.m'),
                               str(GFX / 'totk_taa.m'), str(GFX / 'fps_overlay.c'),
                               '-framework', 'Cocoa', '-framework', 'Metal', '-framework', 'MetalFX',
                               '-framework', 'QuartzCore', '-framework', 'CoreVideo', '-o', str(executable), *flags]
                    build = subprocess.run(command, capture_output=True, text=True, timeout=180)
                    self.assertEqual(build.returncode, 0, build.stdout + build.stderr[-4000:])
                    folder = Path(directory) / (version + '-settings')
                    folder.mkdir()
                    env = {k: v for k, v in os.environ.items() if not k.startswith(('TOTK_', 'DM_', 'MNG_'))}
                    env.update(SETTINGS_TEST_DIR=str(folder), TOTK_UI_LANG='en')
                    run = subprocess.run([str(executable), 'window-res'], capture_output=True, text=True, timeout=60, env=env)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-4000:])
                    self.assertIn('pass: window resolution switch', run.stdout)


if __name__ == '__main__':
    unittest.main()
