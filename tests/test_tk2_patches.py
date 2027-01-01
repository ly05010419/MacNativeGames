"""Tears of the Kingdom NS2's game-code patches (games/totk/runtime/tk2_patches.h through game_patches_ns2.c, GAME_TOTK2),
compiled without game files against a module image laid out as the NS2 main that holds the verified words at every site
(tests/test_tk2_patches.c).

- The real-time frame step: without it the game advanced one fixed 1/60 s step per presented frame, so uncapped at 98 fps
  its clock ran 50 minutes in 30 s where the Switch 1 version's ran 30. With it the clock ran 0.935 game minutes a second
  against the Switch 1 version's 0.957 (same save, a picture every 2 s, 2026-12-10). Checked: the patched words, the data
  page the game reads, the mean of the last five present intervals with its hitch cut and restart, and "framestep".
- The trampoline check and the fade counters: 1.4.3's high-frame-rate fixes at the NS2 Edition's own sites, in veneers
  in the patch-area tail. Checked: every site and veneer word, and the branch back.
- At least one physics step a frame (shared/runtime/physics_steps.h): the calls at both places that count the steps, and
  their veneer; tests/test_physics_steps.py runs that code.
- Cloth and hair get no patch: the NS2 Edition's clock already includes the frame ratio (the header's comment).
- The settings panel's resolution (tk2_canvas.h; user 2026-12-11: "[分辨率 1080p, 画面比例 16:9] 为什么 不能调整？"): the
  game's display-0 setter, its "publish?" test and its publication go through three veneers, so the game's own size is
  what the game sets and a requested canvas is published by the game's own code on its own thread. Checked: the
  branches, the words they rely on, and what the veneers do, run by a small interpreter of the instructions they use
  (any other fails) against the game's flow at those words: no register they do not own changes, the game draws at,
  publishes and crops to each picked size once, back to its own size after other sizes (run r1-res had read the
  previous request back as the game's own), a size the game sets later followed or kept under a pick, and the scaled
  output (flags bit 4) left to the game. The modes the panel gets: nothing before the game set its canvas, then its own
  2048x1152, 720p and 2K (with MetalFX as on 1.4.3), and 4K and 4K + MetalFX to 5K (1.4.3's picture_4k_to_5k: the 4K
  canvas, MetalFX to a fixed 5120x2880) only with the 3840x2160 heap overlay build_app.py makes (the
  game's own heaps crashed above 2560x1440; with the overlay its 4K canvas ran, run i4-canvas), whose extra_kib grows
  the application pool.
- The settings panel's aspect ratio (aspect_patch.h through tk2_patches.h patch_aspect, as on 1.4.3; same user question,
  the "画面比例 16:9" row): the four places that hand sead's perspective projection its ratio (+0xb0) are 1.4.3's four
  (camera update, camera setup, two viewports), the words around them the same. Checked: each site's B to its stub,
  every stub word decoded (the game's instruction, the data page's ratio at +56 in its place while one is set, the
  branch back), the store after each site kept, the panel's ratios (16:10, 21:9, 32:9, a window's shape) on the data
  page and 16:9 as 0, out-of-range ratios refused, the canvas's slots beside it untouched, and TOTK_ASPECT=21:9 as the
  starting ratio. The stubs stay in with every switch off, as on 1.4.3: with no ratio they keep the game's own value.
- TOTK_REALTIME=0, TOTK_HIGHFPS_FIX=0, TOTK_FADE_FIX=0 and TOTK_OUTPUT_RES=0 leave what they cover as shipped; a module
  whose code differs, or whose veneer space is in use, is refused."""
from pathlib import Path
import ast
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
SWITCHES = ('TOTK_REALTIME', 'TOTK_HIGHFPS_FIX', 'TOTK_FADE_FIX', 'TOTK_EXCL_ACQUIRE', 'TOTK_OUTPUT_RES',
            'TOTK_ROMFS_PATCHES_OUT', 'TOTK_ASPECT', 'TOTK_ASPECT_VERT', 'TOTK_LOD_SCALE', 'TOTK_FAR_SCALE',
            'TOTK_FOV_SCALE', 'TOTK_SHADOW_SCALE', 'TOTK_EXPORT_IOS', 'TOTK_VR_HEADLOOK', 'TOTK_VR_CONTROL',
            'TOTK_CAMERA_SETTINGS', 'TOTK_FIXED_RES', 'TOTK_RENDER_RES', 'TOTK_RESOURCE_EXTRA_MB', 'TOTK_ROMFS_MODS',
            'TOTK_APP_POOL', 'TOTK_MOUSE_DIRECT', 'TOTK_AUTO_ATTACH', 'TOTK_AUTO_ATTACH_LOG',
            'TOTK_SURVEY')
ASPECT_LINE = ('Tears of the Kingdom NS2 aspect ratio: the settings panel picks Auto / 16:9 / 16:10 / 21:9 / 32:9, starts at %s; '
               '4 site(s), vertical view kept below 16:9')
OVERLAY_SCRIPT = TOTK / 'scripts/make_output_res_overlay.py'
TK2_4K_EXTRA_KIB = 536576   # make_output_res_overlay.py --version tk2 3840x2160 (run i4-canvas, 2026-12-11)
TK2_5K_EXTRA_KIB = 1118208  # make_output_res_overlay.py --version tk2 5120x2880 (the same formula, 6.25 times the pixels)


@unittest.skipUnless(sys.platform == 'darwin', 'the runtime builds on macOS')
class Tk2Patches(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the patch harness')
        cls.directory = tempfile.TemporaryDirectory()
        cls.executable = Path(cls.directory.name) / 'test-tk2-patches'
        build = subprocess.run(
            [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_TOTK2=1', '-DGAME_NS2=1', '-I' + str(TOTK / 'runtime'),
             '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(ROOT / 'tests/test_tk2_patches.c'), str(TOTK / 'runtime/game_patches_ns2.c'),
             str(TOTK / 'runtime/auto_attach.c'),
             '-o', str(cls.executable)],
            capture_output=True, text=True)
        if build.returncode:
            cls.directory.cleanup()
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_mode(self, mode, **env):
        environment = {k: v for k, v in os.environ.items() if k not in SWITCHES}
        environment.update(env)
        # in an empty folder: the runtime looks for the heap overlay under extracted/tk2/romfs-patches-out by default
        return subprocess.run([str(self.executable), mode], capture_output=True, text=True, env=environment, timeout=60,
                              cwd=self.directory.name)

    def assert_passes(self, mode, **env):
        result = self.run_mode(mode, **env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'0 failures; {mode}', result.stdout)
        return result

    def test_every_patch_in_place(self):
        result = self.assert_passes('patch')
        self.assertIn('real-time frame step: producer and second path at 9 guarded words', result.stderr)
        self.assertIn('trampoline check at the game\'s own 60 Hz scale', result.stderr)
        self.assertIn('fade counters at least 1 at 4 sites', result.stderr)
        self.assertIn('at least one physics step a frame at 2 sites', result.stderr)
        self.assertIn('a target with no ForSale link has an empty list', result.stderr)
        self.assertIn('resolution: up to 2560x1440 (the game\'s own heaps; no 3840x2160 heap overlay in this app)', result.stderr)
        self.assertIn('canvas: the settings panel picks it up to 2560x1440', result.stderr)
        self.assertIn('fixed resolution (TOTK_FIXED_RES): dynamic resolution held at 100 % (1 instruction at main+0x6b8b8c)', result.stderr)
        self.assertNotIn('render resolution (TOTK_RENDER_RES)', result.stderr)
        self.assertIn(ASPECT_LINE % '16:9', result.stderr)   # Auto is a choice, never the start
        self.assertIn('Tears of the Kingdom NS2 effects page: LOD distance x1 at 12 sites, render distance x1, field of view '
                      'scaled, shadow resolution x1 (cascades and the sun\'s map), depth of field on', result.stderr)

    def test_auto_attach_defaults_off(self):
        self.assertIn('optional arrow repeat installed (off)', self.assert_passes('patch').stderr)

    def test_auto_attach_explicit_opt_in(self):
        self.assertIn('optional arrow repeat installed (on)', self.assert_passes('patch', TOTK_AUTO_ATTACH='1').stderr)

    def test_the_camera_distance_hook(self):
        """1.4.3's camera hook (totk_vr_headlook.h) at this program's camera update and view-0 setter: the harness checks
        the veneers and runs the real path, entry -> shared hook -> back, the camera moved 3 m back (2026-12-13)."""
        result = self.assert_passes('patch')
        self.assertIn('[vr] head look: camera hook at main+0x6e0664, all native views at main+0x2b8d7c', result.stderr)
        self.assertIn('camera distance (third person): +300 cm', result.stderr)

    def test_the_benchmark_camera_is_survey_only(self):
        """TOTK_SURVEY=1 installs the look-at and FOV override at main+0x6e04e8; without it main+0x6e04e8 stays untouched."""
        result = self.assert_passes('bench-cam', TOTK_SURVEY='1')
        self.assertIn('Tears of the Kingdom NS2 benchmark camera: look-at and FOV override at main+0x6e04e8', result.stderr)
        for mode, message in (('mismatch-bench-cam', 'benchmark camera code differs from verified 1.4.3'),
                              ('bench-cam-tail-in-use', 'benchmark camera veneer space in use')):
            with self.subTest(mode):
                res = self.run_mode(mode, TOTK_SURVEY='1')
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn(message, res.stdout)
        exported = self.run_mode('patch', TOTK_SURVEY='1', TOTK_EXPORT_IOS='1')
        self.assertNotIn('benchmark camera:', exported.stderr)

    def test_a_head_look_that_cannot_go_in_switches_off(self):
        """As on 1.4.3: the camera code differs, its veneer space holds a byte, or TOTK_VR_HEADLOOK=0: the game's code
        stays as it is and the settings panel leaves the camera distance row out; nothing else changes."""
        for mode, env, message in (('mismatch-headlook', {}, "[vr] head look: the camera code is not Tears of the Kingdom NS2's"),
                                   ('headlook-tail-in-use', {}, '[vr] head look: patch area tail at'),
                                   ('no-headlook', {'TOTK_VR_HEADLOOK': '0'}, '')):
            with self.subTest(mode):
                result = self.assert_passes(mode, **env)
                self.assertIn(message, result.stderr)
                self.assertNotIn('[vr] head look: camera hook', result.stderr)

    def test_effects_page_from_the_environment(self):
        """TOTK_*_SCALE set the start factors; out of range stops the start; the iOS export leaves the game's code."""
        result = self.run_mode('as-shipped', TOTK_REALTIME='0', TOTK_HIGHFPS_FIX='0', TOTK_OUTPUT_RES='0', TOTK_FIXED_RES='0',
                               TOTK_LOD_SCALE='4', TOTK_FAR_SCALE='2', TOTK_FOV_SCALE='1.2', TOTK_SHADOW_SCALE='2')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('LOD distance x4 at 12 sites, render distance x2, field of view scaled, shadow resolution x2', result.stderr)
        result = self.run_mode('patch', TOTK_FOV_SCALE='3')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('factor out of range', result.stdout)
        result = self.run_mode('patch', TOTK_EXPORT_IOS='1')
        self.assertNotIn('effects page:', result.stderr)

    def test_aspect_ratio_from_the_start(self):
        """TOTK_ASPECT=21:9 starts on that ratio (the panel then offers it too); TOTK_ASPECT=0 starts on 16:9; VR holds its ratio across Auto's screen changes; a malformed TOTK_ASPECT stops the start."""
        result = self.assert_passes('aspect-start', TOTK_ASPECT='21:9')
        self.assertIn(ASPECT_LINE % '2.3333 (TOTK_ASPECT)', result.stderr)
        result = self.assert_passes('aspect-zero', TOTK_ASPECT='0')
        self.assertIn(ASPECT_LINE % '16:9', result.stderr)
        self.assert_passes('aspect-vr-hold', TOTK_ASPECT_VERT='1')
        result = self.run_mode('patch', TOTK_ASPECT='wide')
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('TOTK_ASPECT must be <w>:<h>, <w>x<h> or a ratio between 0.5 and 8', result.stdout)

    def overlay(self, sizes=(('3840x2160', TK2_4K_EXTRA_KIB),), **record):
        """A folder of heap overlays (3840x2160, and 5120x2880 for native 5K), each overlay.json written as
        make_output_res_overlay.py writes it."""
        root = Path(tempfile.mkdtemp(dir=self.directory.name))
        for size, kib in sizes:
            (root / size).mkdir()
            fields = dict(script='make_output_res_overlay.py', script_sha256='0' * 64, version='tk2', size=size,
                          scene=None, extra_kib=kib, heapdef=None, heapdef_sha256=None)
            fields.update(record)
            (root / size / 'overlay.json').write_text(json.dumps(fields, indent=2) + '\n')
        return str(root)

    def test_4k_with_the_heap_overlay(self):
        """With the build's 3840x2160 overlay the panel offers 4K and the pool grows by its extra_kib; another game's
        overlay is not taken for it."""
        result = self.assert_passes('overlay', TOTK_ROMFS_PATCHES_OUT=self.overlay())
        self.assertIn('resolution: up to 3840x2160 (the 3840x2160 heap overlay)', result.stderr)
        result = self.assert_passes('patch', TOTK_ROMFS_PATCHES_OUT=self.overlay(version='dkb'))
        self.assertIn('is not a tk2 heap overlay; the game\'s own heaps', result.stderr)

    def test_native_5k_with_its_heap_overlay(self):
        """build_app.py --native-5k adds the 5120x2880 overlay beside the 4K one: the panel then offers native 5K too, the
        pool grows by the 5K overlay's extra_kib (romfs.c loads the capacity's folder), and 4K and 4K + MetalFX to 5K
        stay. As on 1.4.3, native 5K is the Mac's only."""
        result = self.assert_passes('overlay5k', TK2_TEST_EXTRA_KIB=str(TK2_5K_EXTRA_KIB), TOTK_ROMFS_PATCHES_OUT=self.overlay(
            (('3840x2160', TK2_4K_EXTRA_KIB), ('5120x2880', TK2_5K_EXTRA_KIB))))
        self.assertIn('resolution: up to 5120x2880 (the 5120x2880 heap overlay)', result.stderr)
        self.assertIn('swapchain 5120x2880 (the largest canvas)', result.stderr)

    def test_the_sites_a_code_mod_may_not_change(self):
        """games/totk/scripts/tk2_runtime_sites.txt is what the runtime's patches check or write in main's text (the
        harness's sites mode, every patch on): scripts/patch_sites.py refuses a code mod that edits one of them
        (mod_exefs.py), so a patch added to the runtime cannot be left out of it. TK2_SITES_WRITE=1 writes it again."""
        result = self.run_mode('sites', TOTK_RENDER_RES='1920x1080', TOTK_ROMFS_PATCHES_OUT=self.overlay(
            (('3840x2160', TK2_4K_EXTRA_KIB), ('5120x2880', TK2_5K_EXTRA_KIB))), TOTK_RESOURCE_EXTRA_MB='1024')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        found = [line for line in result.stdout.splitlines() if line.startswith('0x')]
        self.assertGreater(len(found), 50)   # 87 on 2026-12-13
        self.assertIn('0xc0b22c', found)   # the swapchain's size, only written with the 5K overlay
        self.assertIn('0x6b8b8c', found)   # fixed resolution (TOTK_FIXED_RES)
        self.assertIn('0x6bb420', found)   # manual render resolution (TOTK_RENDER_RES)
        self.assertIn('0x6b7178', found)   # render resolution canvas-sync veneer site
        self.assertIn('0xca7140', found)   # the resource-memory constant, written when mods / TOTK_RESOURCE_EXTRA_MB are on
        table = TOTK / 'scripts/tk2_runtime_sites.txt'
        text = ('# The words of the Nintendo Switch 2 Edition main\'s text that the runtime\'s patches check or write\n'
                '# (tests/test_tk2_patches.py writes it with TK2_SITES_WRITE=1; scripts/patch_sites.py reads it)\n'
                + ''.join(line + '\n' for line in found))
        if os.environ.get('TK2_SITES_WRITE') == '1':
            table.write_text(text)
        self.assertEqual(table.read_text(), text, 'run the test with TK2_SITES_WRITE=1 after changing a tk2 patch')

    def test_the_swapchain_code_is_checked(self):
        """With the 5K overlay the game's display size is rewritten (main+0xc0b22c / 0xc0b230): a word that differs stops
        the game; with only the 4K one those words are not read."""
        overlays = self.overlay((('3840x2160', TK2_4K_EXTRA_KIB), ('5120x2880', TK2_5K_EXTRA_KIB)))
        result = self.run_mode('mismatch-swapchain', TOTK_ROMFS_PATCHES_OUT=overlays)
        self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
        self.assertIn('the display-size code differs from the verified program', result.stdout)
        self.assertNotIn('swapchain', self.assert_passes('overlay', TOTK_ROMFS_PATCHES_OUT=self.overlay()).stderr)

    def test_the_overlay_script_writes_what_the_runtime_reads(self):
        """The runtime reads "version" and "extra_kib" from the overlay.json the script writes (json.dumps, indent 2),
        and the script's tk2 heaps grow by the 1.4.3 formula over the game's own 2048x1152: 536576 KiB for 4K."""
        source = OVERLAY_SCRIPT.read_text()
        for text in ("elif version == 'tk2':", 'DTA_KIB, GRAPHICS_KIB = 212992, 403456', 'BASE_W, BASE_H = 2048, 1152',
                     'version=version', 'extra_kib=extra', 'indent=2) + '):
            self.assertIn(text, source)
        function = next(node for node in ast.parse(source).body
                        if isinstance(node, ast.FunctionDef) and node.name == 'extra_kib')
        space = dict(math=math, BASE_W=2048, BASE_H=1152, DTA_KIB=212992, SCENE_W=1600, SCENE_H=900)
        exec(compile(ast.Module([function], []), str(OVERLAY_SCRIPT), 'exec'), space)
        self.assertEqual(space['extra_kib'](3840, 2160), TK2_4K_EXTRA_KIB)
        self.assertEqual(space['extra_kib'](5120, 2880), TK2_5K_EXTRA_KIB)
        self.assertEqual(space['extra_kib'](2048, 1152), 0)

    def test_fixed_res_and_render_res(self):
        """TOTK_FIXED_RES holds DRS at 100 % by default (TOTK_FIXED_RES=0 leaves it dynamic); TOTK_RENDER_RES sets a
        manual 16:9 multiple-of-8 3D scene size within this start's heap capacity (unset, 0, or VR leaves code untouched)."""
        result = self.assert_passes('no-fixed-res', TOTK_FIXED_RES='0')
        self.assertNotIn('fixed resolution (TOTK_FIXED_RES)', result.stderr)
        result = self.assert_passes('patch', TOTK_RENDER_RES='0')
        self.assertNotIn('render resolution (TOTK_RENDER_RES)', result.stderr)
        result = self.assert_passes('render-res', TOTK_RENDER_RES='1280x720')
        self.assertIn('render resolution (TOTK_RENDER_RES): scene 1280x720 (4 words at main+0x6bb420', result.stderr)
        self.assert_passes('render-res-no-canvas', TOTK_RENDER_RES='1280x720', TOTK_OUTPUT_RES='0')
        self.assert_passes('render-res-no-canvas-2k', TOTK_RENDER_RES='2560x1440', TOTK_OUTPUT_RES='0')
        self.assert_passes('render-res-drs', TOTK_RENDER_RES='1280x720', TOTK_FIXED_RES='0')

        # Heap capacity ceiling: without 4K/5K overlay (or with TOTK_OUTPUT_RES=0), native heaps cap at 2560x1440.
        ov4k = self.overlay()
        ov5k = self.overlay((('3840x2160', TK2_4K_EXTRA_KIB), ('5120x2880', TK2_5K_EXTRA_KIB)))
        for label, env in (('4k-without-overlay', {'TOTK_RENDER_RES': '3840x2160'}),
                           ('4k-with-output-res-0', {'TOTK_RENDER_RES': '3840x2160', 'TOTK_OUTPUT_RES': '0',
                                                     'TOTK_ROMFS_PATCHES_OUT': ov4k}),
                           ('5k-with-4k-overlay-only', {'TOTK_RENDER_RES': '5120x2880', 'TOTK_ROMFS_PATCHES_OUT': ov4k})):
            with self.subTest(label):
                res = self.run_mode('patch', **env)
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn('TOTK_RENDER_RES exceeds available heap capacity', res.stdout)
        self.assert_passes('render-res-4k', TOTK_RENDER_RES='3840x2160', TOTK_ROMFS_PATCHES_OUT=ov4k)
        self.assert_passes('render-res-5k', TOTK_RENDER_RES='5120x2880', TOTK_ROMFS_PATCHES_OUT=ov5k)
        # IEEE-754 1-ULP quantization regression cases on 1280x720 / 2560x1440 / 5120x2880 canvases.
        self.assert_passes('render-res-1664', TOTK_RENDER_RES='1664x936')
        self.assert_passes('render-res-2688', TOTK_RENDER_RES='2688x1512', TOTK_ROMFS_PATCHES_OUT=ov4k)
        self.assert_passes('render-res-3328', TOTK_RENDER_RES='3328x1872', TOTK_ROMFS_PATCHES_OUT=ov4k)

        # VR owns non-16:9 per-eye render targets: TOTK_RENDER_RES is ignored cleanly while VR is active.
        res = self.assert_passes('render-res-vr', TOTK_VR_CONTROL='1', TOTK_RENDER_RES='1280x720')
        self.assertIn('ignored while VR is active', res.stderr)

        # Strict decimal parsing and 32-bit wrap / overflow protection.
        for bad in ('960x540x', '32x32', '6000x3000', '1080p', '-1280x720', '+1280x720', ' 1280x720',
                    '1280x+720', '1280x-720', '1280x 720', '1280x720 ', '0x500x720',
                    '4294968576x720', '18446744073709551616x720'):
            with self.subTest(bad):
                res = self.run_mode('patch', TOTK_RENDER_RES=bad)
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn('TOTK_RENDER_RES must be <width>x<height>', res.stdout)

        # 16:9 aspect consistency and multiple-of-8 alignment (engine quantizes layers to multiples of 8).
        for bad in ('1280x800', '1920x1200', '64x64', '1296x729', '1281x721', '1600x900', '960x540'):
            with self.subTest(bad):
                res = self.run_mode('patch', TOTK_RENDER_RES=bad)
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn('TOTK_RENDER_RES must be a 16:9 <width>x<height> with multiples of 8', res.stdout)

    def test_the_switches_leave_the_game_as_shipped(self):
        self.assert_passes('as-shipped', TOTK_REALTIME='0', TOTK_HIGHFPS_FIX='0', TOTK_OUTPUT_RES='0', TOTK_FIXED_RES='0')
        self.assert_passes('realtime-only', TOTK_HIGHFPS_FIX='0')
        self.assert_passes('no-fade', TOTK_FADE_FIX='0')
        self.assert_passes('no-canvas', TOTK_OUTPUT_RES='0')

    def test_resource_memory_patch_and_refusal(self):
        """With TOTK_RESOURCE_EXTRA_MB (or a mod manifest), main+0xca7140 grows from 0x43400000; any mismatch at the
        load or its callee's mov x19, x4 stops the start before writing."""
        result = self.assert_passes('resource', TOTK_RESOURCE_EXTRA_MB='1024')
        self.assertIn('Tears of the Kingdom NS2 resource memory: +1024 MiB for the player\'s mods (TOTK_RESOURCE_EXTRA_MB)',
                      result.stderr)
        for mode in ('mismatch-resource', 'mismatch-resource-callee'):
            with self.subTest(mode):
                refused = self.run_mode(mode, TOTK_RESOURCE_EXTRA_MB='1024')
                self.assertEqual(refused.returncode, 3, refused.stdout + refused.stderr)
                self.assertIn('resource-memory code differs from verified 1.4.3', refused.stdout)

    def test_code_that_differs_is_refused(self):
        """One word differs at a site of each patch, or the veneer space holds a byte: the game stops before anything
        is written over unknown code."""
        for mode, env, message in (('mismatch-step', {}, 'frame-step code differs from verified 1.4.3'),
                                   ('mismatch-bounce', {}, 'trampoline check differs from verified 1.4.3'),
                                   ('mismatch-fade', {}, 'fade code differs from verified 1.4.3'),
                                   ('mismatch-canvas', {}, 'display-configuration code differs from verified 1.4.3'),
                                   ('mismatch-setter', {}, 'display-configuration code differs from verified 1.4.3'),
                                   ('mismatch-aspect', {}, 'aspect-ratio code differs from verified 1.4.3'),
                                   ('tail-in-use', {}, 'fade veneer space in use'),
                                   ('canvas-tail-in-use', {}, 'canvas veneer space in use'),
                                   ('aspect-tail-in-use', {}, 'aspect patch: text padding in use'),
                                   ('mismatch-effects', {}, 'effects page patch: the game\'s code does not match'),
                                   ('mismatch-lod', {}, 'effects page patch: the LOD code does not match'),
                                   ('effects-tail-in-use', {}, 'effects page patch: stub space in use'),
                                   ('mismatch-prompt', {}, 'prompt cache: unexpected flush call'),
                                   ('prompt-tail-in-use', {}, 'prompt cache: veneer space occupied'),
                                   ('mismatch-physics', {}, 'physics-step code differs from verified 1.4.3'),
                                   ('physics-tail-in-use', {}, 'physics-step veneer space in use'),
                                   ('mismatch-sale', {}, 'for-sale list code differs from verified 1.4.3'),
                                   ('mismatch-sale-count', {}, 'for-sale list code differs from verified 1.4.3'),
                                   ('mismatch-fixed-res', {}, 'fixed resolution code differs from verified 1.4.3'),
                                   ('mismatch-render-res', {'TOTK_RENDER_RES': '1280x720'}, 'render-resolution code differs from verified 1.4.3'),
                                   ('mismatch-render-sync', {'TOTK_RENDER_RES': '1280x720'}, 'render-resolution scale code differs from verified 1.4.3'),
                                   ('render-res-tail-in-use', {'TOTK_RENDER_RES': '1280x720'}, 'render-resolution veneer space in use'),
                                   ('mismatch-mouse', {}, 'direct mouse camera code differs from verified 1.4.3'),
                                   ('mouse-tail-in-use', {}, 'direct mouse camera veneer space in use')):
            with self.subTest(mode):
                result = self.run_mode(mode, **env)
                self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                self.assertIn(message, result.stdout)


if __name__ == '__main__':
    unittest.main()
