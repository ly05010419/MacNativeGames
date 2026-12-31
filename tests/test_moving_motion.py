"""Tears of the Kingdom NS2 (GAME_TOTK2) and Breath of the Wild NS2 (GAME_BOTW2) on the Mac:
moving-object and second-camera motion vectors for MetalFX frame interpolation and temporal edge
smoothing (totk_moving.h, ported from PR #2650 by @Enokine).
The kernels run on the GPU on synthetic depth (tests/moving_probe.m), alongside CPU unit probes
for TOTK's 10 m grid cell origin (vp_c7[7].xyz) and 3-slot reservation."""
import ast
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GFX = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


def mfx_source():
    """The MSL of mfx_mv as totk_mfx.m holds it: its string literals joined."""
    text = (GFX / 'totk_mfx.m').read_text()
    block = text[text.index('static const char *src ='):]
    block = block[:block.index('MTLCompileOptions')]
    return ''.join(ast.literal_eval(m) for line in block.splitlines() if not line.strip().startswith('//')
                   for m in re.findall(r'"(?:[^"\\]|\\.)*"', line))


class Scope(unittest.TestCase):
    def test_only_totk2_and_botw2_on_the_mac(self):
        hdr_guard = '#if (defined(GAME_TOTK2) || defined(GAME_BOTW2)) && !TARGET_OS_IPHONE'
        guard = hdr_guard + '\n#define %s 1'
        for name, macro in (('nvn_mtl.m', 'MOVING_MOTION'), ('totk_mfx.m', 'MFX_MOVING'), ('totk_taa.m', 'TAA_MOVING')):
            self.assertIn(guard % macro, (GFX / name).read_text(), name)
        mfx_h = (GFX / 'totk_mfx.h').read_text()
        taa_h = (GFX / 'totk_taa.h').read_text()
        self.assertEqual(mfx_h.count(hdr_guard), 2, 'totk_mfx.h')
        self.assertEqual(taa_h.count(hdr_guard), 1, 'totk_taa.h')

    def test_nothing_is_read_while_both_are_off(self):
        text = (GFX / 'totk_moving_cam.inc').read_text()
        self.assertIn('if (g_mcam_done || !(mfx_enabled() || taa_active())) { g_mcam_in = 0; return; }', text)

    def test_diagnostic_logs_gated_by_env(self):
        for inc in ('totk_moving_cam.inc', 'totk_moving_obj.inc'):
            self.assertIn('TOTK_MFX_MOVING_LOG', (GFX / inc).read_text(), inc)

    def test_tk2_origin_and_slot_rules_present(self):
        text = (GFX / 'totk_moving_obj.inc').read_text()
        self.assertIn('#ifdef GAME_TOTK2', text)
        self.assertIn('v->mov_origin == MOV_ORIGIN_UNKNOWN', text)
        self.assertIn('v->mov_origin == MOV_ORIGIN_REG4_112', text)
        self.assertIn('u4->addr + 112', text)
        self.assertIn('mobj_apply_origin', text)

    def test_non_tk2_targets_strictly_isolated(self):
        mfx = (GFX / 'totk_mfx.m').read_text()
        taa = (GFX / 'totk_taa.m').read_text()
        mtl = (GFX / 'nvn_mtl.m').read_text()
        # Non-TK2 builds retain the exact 256-byte parameter buffers and 1-buffer argument tables.
        self.assertIn('ad.maxBufferBindCount = 1; ad.maxTextureBindCount = 3;', mfx)
        self.assertIn('newBufferWithLength:256 options:MTLResourceStorageModeShared', mfx)
        self.assertIn('ad.maxBufferBindCount = 1; ad.maxTextureBindCount = 5;', taa)
        self.assertIn('newBufferWithLength:256 options:MTLResourceStorageModeShared', taa)
        # Slot pinning is strictly behind MOVING_MOTION; load-time origin scan is strictly behind MOVING_MOTION && GAME_TOTK2.
        self.assertIn('mfx_slot_present_pin(slot);', mtl)
        self.assertIn('pq_unpin_interp', mtl)
        self.assertIn('it.interp_pinned && !it.interp_shown', mtl)
        self.assertIn('#ifdef MOVING_MOTION\n        mcam_note_main(u->addr, cam);\n#endif', mtl)
        self.assertIn('#if defined(MOVING_MOTION) && defined(GAME_TOTK2)\n    uint8_t mov_origin;', mtl)
        self.assertIn('#if defined(MOVING_MOTION) && defined(GAME_TOTK2)\nstatic void mov_scan_origin(', mtl)
        self.assertIn('#if defined(MOVING_MOTION) && defined(GAME_TOTK2)\n        if (stage == 0) mov_scan_origin(o, j[@"bindings"], full);', mtl)


@unittest.skipUnless(sys.platform == 'darwin', 'Metal runs on macOS')
class Probe(unittest.TestCase):
    def _run_probe(self, extra_flags):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        with tempfile.TemporaryDirectory() as directory:
            executable, source = Path(directory) / 'moving', Path(directory) / 'mfx_mv.metal'
            source.write_text(mfx_source())
            build = subprocess.run([compiler, '-fobjc-arc', '-Wall', '-Wextra', '-Werror', *extra_flags,
                                    '-I' + str(GFX), str(ROOT / 'tests/moving_probe.m'),
                                    '-framework', 'Foundation', '-framework', 'Metal', '-o', str(executable)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable), str(source)], capture_output=True, text=True, timeout=60)
            if run.returncode == 77:
                self.skipTest('no Metal device')
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertEqual(run.stdout.count(' ok '), 28, run.stdout)

    def _run_obj_probe(self, extra_flags, include_tk2_origin=False, include_bw2_slots=False):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'moving_obj'
            build = subprocess.run([compiler, '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                    *extra_flags, '-I' + str(GFX), '-I' + str(GFX / 'include'),
                                    str(ROOT / 'tests/moving_obj_probe.m'),
                                    '-framework', 'Foundation', '-framework', 'Metal', '-o', str(executable)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            base_env = {k: v for k, v in os.environ.items() if k != 'TOTK_MFX_MOVING_LOG'}
            modes = [
                ('alloc_fail_1', 4, base_env),
                ('alloc_fail_2', 4, base_env),
                ('match_and_logs', 5, base_env),
                ('logs_enabled', 2, {**base_env, 'TOTK_MFX_MOVING_LOG': '1'}),
                ('main_cam_small_first', 4, base_env),
            ]
            if include_bw2_slots:
                modes.append(('bw2_obj_slots', 3, base_env))
            if include_tk2_origin:
                modes.append(('tk2_origin_and_slots', 10, base_env))
            for mode, want_ok, env in modes:
                run = subprocess.run([str(executable), mode], capture_output=True, text=True, timeout=60, env=env)
                self.assertEqual(run.returncode, 0, f'{mode}: {run.stdout}{run.stderr}')
                self.assertEqual(run.stdout.count(' ok '), want_ok, f'{mode}: {run.stdout}')

    def _run_slot_probe(self, extra_flags):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'moving_slot'
            build = subprocess.run([compiler, '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                                    *extra_flags, '-I' + str(GFX), str(ROOT / 'tests/moving_slot_probe.m'),
                                    '-framework', 'Foundation', '-framework', 'Metal', '-framework', 'MetalFX',
                                    '-framework', 'QuartzCore', '-o', str(executable)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True, timeout=60)
            if run.returncode == 77:
                self.skipTest('no Metal 4 MetalFX device')
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertGreaterEqual(run.stdout.count(' ok '), 35, run.stdout)

    def test_probe_tk2(self):
        self._run_probe(['-DGAME_TOTK2=1', '-DGAME_NS2=1'])

    def test_probe_botw2(self):
        self._run_probe(['-DGAME_BOTW2=1', '-DGAME_NS2=1'])

    def test_obj_alloc_matching_and_tk2_origin(self):
        self._run_obj_probe(['-DGAME_TOTK2=1', '-DGAME_NS2=1'], include_tk2_origin=True)

    def test_obj_alloc_and_matching_botw2(self):
        self._run_obj_probe(['-DGAME_BOTW2=1', '-DGAME_NS2=1'], include_tk2_origin=False, include_bw2_slots=True)

    def test_mfx_slot_reservation_tk2(self):
        self._run_slot_probe(['-DGAME_TOTK2=1', '-DGAME_NS2=1'])

    def test_mfx_slot_reservation_botw2(self):
        self._run_slot_probe(['-DGAME_BOTW2=1', '-DGAME_NS2=1'])

    def test_camera_ubo_macros(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        cases = (
            (['-DGAME_BOTW=1', '-DGAME_BOTW190=1'], 0, 2336),
            (['-DGAME_BOTW2=1', '-DGAME_NS2=1'], 0, 2336),
            (['-DGAME_TOTK2=1', '-DGAME_NS2=1'], 1, 2368),
        )
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / 'check_cam.c'
            src.write_text(
                '#include "nvn_obj.h"\n'
                '_Static_assert(MFX_CAM_SLOT == WANT_SLOT, "MFX_CAM_SLOT mismatch");\n'
                '_Static_assert(MFX_CAM_SIZE == WANT_SIZE, "MFX_CAM_SIZE mismatch");\n'
            )
            for flags, slot, size in cases:
                res = subprocess.run(
                    [compiler, '-std=c11', '-fsyntax-only', '-Wall', '-Wextra', '-Werror',
                     '-I' + str(GFX), '-I' + str(GFX / 'include'),
                     *flags, f'-DWANT_SLOT={slot}', f'-DWANT_SIZE={size}', str(src)],
                    capture_output=True, text=True, timeout=60)
                self.assertEqual(res.returncode, 0, f'{flags}: {res.stdout}{res.stderr}')

    def test_metal_kernels_compile_offline(self):
        compiler = shutil.which('clang')
        xcrun = shutil.which('xcrun')
        if not compiler or not xcrun:
            self.skipTest('clang and xcrun are required')
        with tempfile.TemporaryDirectory() as directory:
            dumper_c = Path(directory) / 'dump_msl.c'
            dumper = Path(directory) / 'dump_msl'
            dumper_c.write_text(
                '#include <stdio.h>\n'
                '#include "taa_kernels.h"\n'
                '#include "totk_moving.h"\n'
                'int main(int argc, char **argv) {\n'
                '  if (argc > 1 && argv[1][0] == \'m\') fputs(mfx_moving_msl, stdout);\n'
                '  else { fputs(taa_kernels_msl, stdout); fputs(taa_moving_msl, stdout); }\n'
                '  return 0;\n'
                '}\n'
            )
            build = subprocess.run(
                [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-DGAME_TOTK2=1', '-DGAME_NS2=1',
                 '-I' + str(GFX), str(dumper_c), '-o', str(dumper)],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            mfx_msl = mfx_source() + subprocess.check_output([str(dumper), 'm'], text=True, timeout=30)
            taa_msl = subprocess.check_output([str(dumper), 't'], text=True, timeout=30)
            for name, msl in (('mfx_mv_moving', mfx_msl), ('taa_mv_moving', taa_msl)):
                metal_path = Path(directory) / f'{name}.metal'
                air_path = Path(directory) / f'{name}.air'
                metal_path.write_text(msl)
                res = subprocess.run(
                    [xcrun, '-sdk', 'macosx', 'metal', '-c', str(metal_path), '-o', str(air_path)],
                    capture_output=True, text=True, timeout=120)
                self.assertEqual(res.returncode, 0, f'{name}: {res.stdout}{res.stderr}')
                self.assertEqual(res.stderr.strip(), '', f'{name} warnings: {res.stderr}')


if __name__ == '__main__':
    unittest.main()
