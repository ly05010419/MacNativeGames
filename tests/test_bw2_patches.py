"""Breath of the Wild NS2's game-code patches (games/totk/runtime/bw2_patches.h through game_patches_ns2.c, GAME_BOTW2),
compiled without game files against an image laid out as the NS2 main (tests/test_bw2_patches.c), which then runs the
patched instructions with the registers the game has there.

The Edition advances a fixed 1/60 s per presented frame and the presenter is uncapped: at about 130 frames a second it
ran more than twice too fast (2026-12-16). Checked: the frame ratio and what follows it (a fade, the UI's animation, held
buttons) at 18 to 130 frames a second; at 60 each companion gives the Edition's own value (the arrows' 0.46875, the
sound's floor 0.5, an emitter's cleared counter); the step is the mean of the last five presents; each switch leaves its
code as shipped; code that differs, and veneer space in use, are refused.

The settings panel's resolution (bw2_canvas.h): the patched docked branch runs at each size and gives the screen and
render widths, the task's size and the viewport that size; a pick made before the graphics exist, or in handheld mode, is
applied once the game is docked; the game's own request is never replaced; 2560x1440, the Edition's own, has one row;
heaps, root, memory and the application pool grow together, 5120x2880 only with the app's native-5k mark."""
from pathlib import Path
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
RATIO = 14   # the words the camera patches change: aspect (12), pouch (1) and FOV (1)
SWITCHES = {'TOTK_PAD_REPEAT': 2, 'TOTK_BLEND_FIRST_STEP': 1, 'TOTK_SOUND_FRAME': 1, 'TOTK_ARROW_GRAVITY': 1,
            'TOTK_KF_ANGLE': 1, 'TOTK_EMIT_WAIT': 1, 'TOTK_PHYS_TICK': 5, 'TOTK_OUTPUT_RES': 9}   # the words each one's patch changes


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'runs the patched code: an Apple chip')
class Bw2Patches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the patch harness')
        cls.directory = tempfile.TemporaryDirectory()
        cls.executable = Path(cls.directory.name) / 'test-bw2-patches'
        build = subprocess.run(
            [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_BOTW2=1', '-DGAME_NS2=1', '-I' + str(TOTK / 'runtime'),
             '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(ROOT / 'tests/test_bw2_patches.c'), str(TOTK / 'runtime/game_patches_ns2.c'),
             '-framework', 'CoreFoundation', '-o', str(cls.executable)], capture_output=True, text=True)
        if build.returncode:
            cls.directory.cleanup()
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_mode(self, *arguments, cwd=None, **env):
        environment = {k: v for k, v in os.environ.items()
                       if k not in SWITCHES and k not in ('TOTK_REALTIME', 'TOTK_FOV_SCALE', 'TEST_FOV_FILE',
                                                          'TOTK_SHADOW_RES', 'TEST_SHADOW_FILE', 'TOTK_MOVIE_30',
                                                          'TOTK_SURVEY', 'TOTK_EXPORT_IOS')}
        environment['TOTK_MOUSE_DIRECT'] = '0'   # non-mouse patch fixture; mouse camera is tested in test_bw2_mouse_camera.py
        environment['TOTK_PICKED'] = '0'   # non-picked patch fixture; picked object is tested in test_bw2_picked.py
        environment['TOTK_FONT_RES'] = '0'       # non-font/capture fixture; tested in test_bw2_font_capture.py
        environment['TOTK_CAPTURE_RES'] = '0'
        environment.update(env)
        return subprocess.run([str(self.executable), *arguments], capture_output=True, text=True, env=environment, timeout=60,
                              cwd=cwd or self.directory.name)

    def test_the_patched_code_follows_the_measured_frame(self):
        result = self.run_mode('patch')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('0 failures; patch', result.stdout)

    def test_as_shipped(self):
        result = self.run_mode('as-shipped', TOTK_REALTIME='0', TOTK_OUTPUT_RES='0')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'\n{RATIO} words changed', result.stdout)   # the camera's update: with no ratio picked it gives the game's

    def test_the_resolution_does_not_need_the_frame_step(self):
        result = self.run_mode('as-shipped', TOTK_REALTIME='0')
        self.assertIn(f'{9 + RATIO} words changed', result.stdout, result.stderr)

    def test_native_5k_needs_its_mark(self):
        with tempfile.TemporaryDirectory() as app:
            mark = Path(app) / 'extracted/bw2/native-5k'
            mark.parent.mkdir(parents=True)
            mark.write_text('5120x2880\n')
            result = self.run_mode('5k', cwd=app)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_each_switch_leaves_its_own_code(self):
        for name, words in SWITCHES.items():
            with self.subTest(name):
                result = self.run_mode('switch', **{name: '0'})
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(f'{19 + 9 + RATIO - words} words changed', result.stdout)

    def test_fov_env_and_file_startup(self):
        env_res = self.run_mode('fov-start', TOTK_FOV_SCALE='1.25', TEST_FOV_FILE='140')
        self.assertEqual(env_res.returncode, 0, env_res.stdout + env_res.stderr)
        self.assertIn('fov-start scale=1.25 locked=1', env_res.stdout)
        file_res = self.run_mode('fov-start', TEST_FOV_FILE='135\n')
        self.assertEqual(file_res.returncode, 0, file_res.stdout + file_res.stderr)
        self.assertIn('fov-start scale=1.35 locked=0', file_res.stdout)
        reset_res = self.run_mode('fov-start', TEST_FOV_FILE='100\n')
        self.assertEqual(reset_res.returncode, 0, reset_res.stdout + reset_res.stderr)
        self.assertIn('fov-start scale=1 locked=0', reset_res.stdout)
        bad_res = self.run_mode('fov-start', TOTK_FOV_SCALE='9.0')
        self.assertEqual(bad_res.returncode, 0, bad_res.stdout + bad_res.stderr)
        self.assertIn('fov-start scale=1 locked=1', bad_res.stdout)

    def test_shadow_res_2048_and_heaps(self):
        env_res = self.run_mode('shadow-on', TOTK_SHADOW_RES='2048')
        self.assertEqual(env_res.returncode, 0, env_res.stdout + env_res.stderr)
        self.assertIn('shadow-on locked=1 saved=0', env_res.stdout)
        file_res = self.run_mode('shadow-on', TEST_SHADOW_FILE='2048\n')
        self.assertEqual(file_res.returncode, 0, file_res.stdout + file_res.stderr)
        self.assertIn('shadow-on locked=0 saved=2048', file_res.stdout)
        file_reset = self.run_mode('shadow-off', TEST_SHADOW_FILE='off\n')
        self.assertEqual(file_reset.returncode, 0, file_reset.stdout + file_reset.stderr)
        self.assertIn('shadow-off changed=42 locked=0 saved=0', file_reset.stdout)
        override_off = self.run_mode('shadow-off', TOTK_SHADOW_RES='0', TEST_SHADOW_FILE='2048\n')
        self.assertEqual(override_off.returncode, 0, override_off.stdout + override_off.stderr)
        self.assertIn('shadow-off changed=42 locked=1 saved=2048', override_off.stdout)
        no_heaps = self.run_mode('shadow-off', TOTK_SHADOW_RES='2048', TOTK_OUTPUT_RES='0')
        self.assertEqual(no_heaps.returncode, 0, no_heaps.stdout + no_heaps.stderr)
        self.assertIn('shadow-off changed=33 locked=1 saved=0', no_heaps.stdout)
        with tempfile.TemporaryDirectory() as app:
            mark = Path(app) / 'extracted/bw2/native-5k'
            mark.parent.mkdir(parents=True)
            mark.write_text('5120x2880\n')
            res5k = self.run_mode('shadow-on-5k', cwd=app, TOTK_SHADOW_RES='2048')
        self.assertEqual(res5k.returncode, 0, res5k.stdout + res5k.stderr)
        for offset in ('f265f8', 'f2660c'):
            with self.subTest(offset):
                bad = self.run_mode('mismatch', offset, TOTK_SHADOW_RES='2048')
                self.assertEqual(bad.returncode, 3, bad.stdout + bad.stderr)
                self.assertIn('runtime_fail: Breath of the Wild NS2: sun shadow cascade code differs', bad.stdout)

    def test_other_code_is_refused(self):
        for offset, message in (('13cc988', 'frame-step'), ('f3690c', 'frame-step'), ('b69768', 'held-button'),
                                ('8c9f68', 'camera blend'), ('1400fa8', 'sound frame'), ('252548', 'arrow'),
                                ('16606d4', 'moving platform'), ('52074', 'particle emitter'),
                                ('fbfb6c', 'Havok deactivation'), ('1450f24', 'Havok deactivation'),
                                ('fc3124', 'Havok deactivation'), ('fc4160', 'Havok deactivation'),
                                ('1421464', 'Havok deactivation'), ('1421470', 'Havok deactivation'),
                                ('1421478', 'Havok deactivation'), ('142147c', 'Havok deactivation'),
                                ('1421480', 'Havok deactivation'),
                                ('f3da60', 'display mode and heap'), ('db6e20', 'camera ratio'), ('9eacb0', 'pouch camera'),
                                ('db6de8', 'field of view'), ('b6d248', 'field of view'), ('f38f4c', 'display mode and heap')):
            with self.subTest(offset):
                result = self.run_mode('mismatch', offset)
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn(f'runtime_fail: Breath of the Wild NS2: {message} code differs', result.stdout)

    def test_movie_fps_limit_and_kill_switch(self):
        default_res = self.run_mode('movie-fps')
        self.assertEqual(default_res.returncode, 0, default_res.stdout + default_res.stderr)
        self.assertIn('movie-fps active=30 cleared=0', default_res.stdout)
        no_rt = self.run_mode('movie-fps', TOTK_REALTIME='0')
        self.assertEqual(no_rt.returncode, 0, no_rt.stdout + no_rt.stderr)
        self.assertIn('movie-fps active=30 cleared=0', no_rt.stdout)
        off_res = self.run_mode('movie-fps', TOTK_MOVIE_30='0')
        self.assertEqual(off_res.returncode, 0, off_res.stdout + off_res.stderr)
        self.assertIn('movie-fps active=0 cleared=0', off_res.stdout)

    def test_veneer_space_in_use_is_refused(self):
        for at in (0, 33, 70, 100, 180, 260, 295, 340, 376, 412, 512, 520, 620):
            with self.subTest(at):
                result = self.run_mode('tail-in-use', str(at))
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn('veneer space in use', result.stdout)

    def test_bench_cam(self):
        """TOTK_SURVEY=1 installs the LookAt+FOV override at main+0xdb5774 (slot 1536..1656); off and export-ios leave it untouched."""
        res = self.run_mode('bench-cam', TOTK_SURVEY='1')
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('0 failures; bench-cam', res.stdout)
        self.assertIn('Breath of the Wild NS2 benchmark camera: look-at and FOV override at main+0xdb5774', res.stderr)
        exported = self.run_mode('patch', TOTK_SURVEY='1', TOTK_EXPORT_IOS='1')
        self.assertEqual(exported.returncode, 0, exported.stdout + exported.stderr)
        self.assertNotIn('benchmark camera', exported.stderr)
        bad = self.run_mode('mismatch', 'db5774', TOTK_SURVEY='1')
        self.assertEqual(bad.returncode, 3, bad.stdout + bad.stderr)
        self.assertIn('benchmark camera code differs', bad.stdout)
        occupied = self.run_mode('tail-in-use', '1540', TOTK_SURVEY='1')
        self.assertEqual(occupied.returncode, 3, occupied.stdout + occupied.stderr)
        self.assertIn('benchmark camera veneer space in use', occupied.stdout)


if __name__ == '__main__':
    unittest.main()
