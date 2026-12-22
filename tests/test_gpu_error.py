"""Exercise production GPU diagnostics without submitting a hanging GPU workload."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

from tools.builder_jobs import build_errors

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'Apple Metal/Foundation SDK')
class GpuError(unittest.TestCase):
    def test_error_domains_and_delayed_feedback(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'probe'
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                                    '-fsanitize=undefined', f'-I{NVN}', str(ROOT / 'tests/gpu_error_probe.m'),
                                    '-framework', 'Metal', '-framework', 'Foundation', '-o', str(exe)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stderr)
            # Match the launcher's debug-off mode: stderr is discarded.
            run = subprocess.run([str(exe), str(Path(folder) / 'gpu-error.log')], stdout=subprocess.PIPE,
                                 stderr=subprocess.DEVNULL, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout)
            self.assertIn('gpu-error: 41 checks passed', run.stdout)

    def test_a_sent_report_still_names_the_shaders(self):
        """2026-12-22: in reports 1039-1042 (an M1 Max whose graphics card hung in a few compute shaders of Ocarina of
        Time) every candidate read "pipeline=<hex> cs=<hex>-b7530f698e76_b": what is sent loses each run of 32 or more hex
        digits, a key's length, and that rule stays. The report names a shader by its first 16 digits, as the diagnostic
        flags do. In every copy of the header."""
        for game in ('totk', 'cp77'):
            with self.subTest(game=game), tempfile.TemporaryDirectory() as folder:
                exe, report = Path(folder) / 'probe', Path(folder) / 'gpu-error.log'
                build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                                        f'-I{ROOT / "games" / game / "third_party/d2r_gfx/gfx/nvn"}',
                                        str(ROOT / 'tests/gpu_error_probe.m'),
                                        '-framework', 'Metal', '-framework', 'Foundation', '-o', str(exe)],
                                       capture_output=True, text=True, timeout=120)
                self.assertEqual(build.returncode, 0, build.stderr)
                run = subprocess.run([str(exe), str(report)], capture_output=True, text=True, timeout=30)
                sent = build_errors.clean(report.read_text())
                self.assertNotIn('<hex>', sent)
                self.assertIn('bind[0] pipeline=c2df59daf004c904-tg512 cs=786d8a765ae71125-b7530f698e76_b', sent)
                self.assertIn('mesh=786d8a765ae71125-b7530f698e76_b', sent)
                self.assertEqual(run.returncode, 0, run.stderr[-600:])

    def test_there_is_no_other_copy_of_the_report(self):
        copies = sorted(str(p.relative_to(ROOT)) for top in ('games', 'shared') for p in (ROOT / top).glob(
            '**/gfx/nvn/nvn_gpu_error.h') if not p.is_symlink() and p.resolve() == p)
        self.assertEqual(copies, ['games/cp77/third_party/d2r_gfx/gfx/nvn/nvn_gpu_error.h',
                                  'shared/third_party/d2r_gfx/gfx/nvn/nvn_gpu_error.h'])

    def test_bind_trace_is_on_for_ocarina_only_unless_asked(self):
        # Each recorded bind reads a label and retains it on the replay thread; the other games skip it by default.
        with tempfile.TemporaryDirectory() as folder:
            for oot in (False, True):
                exe = Path(folder) / ('probe-oot' if oot else 'probe')
                build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                                        *(['-DGAME_OOT=1'] if oot else []), f'-I{NVN}', str(ROOT / 'tests/gpu_error_probe.m'),
                                        '-framework', 'Metal', '-framework', 'Foundation', '-o', str(exe)],
                                       capture_output=True, text=True, timeout=120)
                self.assertEqual(build.returncode, 0, build.stderr)
                for value, expected in ((None, oot), ('1', True), ('0', False)):
                    env = {k: v for k, v in os.environ.items() if k != 'TOTK_GPU_TRACE'}
                    if value is not None:
                        env['TOTK_GPU_TRACE'] = value
                    run = subprocess.run([str(exe), '--trace-on'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                         text=True, timeout=30, env=env)
                    self.assertEqual(run.stdout.strip(), f'trace={int(expected)} switched={int(not expected)}', (oot, value))
        source = (NVN / 'nvn_mtl.m').read_text()
        self.assertIn('if (gpu_trace_on()) gpu_trace_pipeline(p.label);', source)
        self.assertIn('if (!strcmp(name, "gpu_trace")) { gpu_trace_set(v);', source)

    def test_the_guard_counts_hangs_in_a_row_in_every_copy(self):
        """Reports 903, 1179, 1314 and 1316 (December 2026): two errors 10 to 35 minutes apart, with normal play between
        them, ended the game as "GPU 连续超时". And report 77: Metal's timeout had OutOfMemory under it, and the stop said
        "GPU 连续超时 / 挂起"."""
        copies = [p for p in ROOT.glob('games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m')
                  if p.resolve() == p and 'static void gpu_hang_guard(NSError *error) {' in p.read_text()]
        self.assertEqual({p.parts[-6] for p in copies}, {'totk', 'fefw', 'ark', 'cp77'})
        for copy in copies:
            source, game = copy.read_text(), copy.parts[-6]
            start = source.index('static void gpu_hang_guard(NSError *error) {')
            body = source[start:source.index('\n}', start)]
            self.assertIn('int n = gpu_hangs_in_a_row(clock_gettime_nsec_np(CLOCK_UPTIME_RAW));', body, game)
            self.assertIn('int oom = gpu_error_is_out_of_memory(error);', body, game)
            self.assertLess(body.index('if (n >= 2 && oom) MDIE("GPU 内存不足'), body.index('if (n >= 2) MDIE("GPU 连续超时'), game)

    def test_failure_is_saved_before_waiters_or_guard_can_abort(self):
        source = (NVN / 'nvn_mtl.m').read_text()
        for callback in ('if (f.error) {\n            gpu_error_report', 'if (cb.error) {\n            gpu_error_report'):
            start = source.index(callback)
            body = source[start:source.index('\n        }', start)]
            self.assertLess(body.index('gpu_error_report'), body.index('atomic_store(&g_last_commit_error'))
            if 'gpu_hang_guard' in body:
                self.assertLess(body.index('gpu_error_report'), body.index('gpu_hang_guard'))
        self.assertIn('gpu_trace_pipeline(p.label);', source)
        self.assertIn('setenv("OOT_GPU_ERROR_LOG"', (ROOT / 'games/oot/app/launcher.m').read_text())

    def test_the_first_hang_reports_the_mesh_stage_memory_before_the_game_stops(self):
        # M1 / M2 hangs (#2036 #2040 #2103 #2108 #2112 #2239) are in passes drawing mesh 3439aaa0, whose stage memory is
        # claimed in a spin loop: the slots at the hang tell whether that claim is the cause (2026-11-18)
        source = (NVN / 'nvn_mtl.m').read_text()
        guard = source[source.index('static void gpu_hang_guard('):]
        guard = guard[:guard.index('\n}\n')]
        self.assertLess(guard.index('if (n == 1) mtk_scratch_hang_report();'), guard.index('if (n >= 2) MDIE('))
        tasks = (NVN / 'nvn_mesh_tasks.inc').read_text()
        report = tasks[tasks.index('static void mtk_scratch_hang_report(void) {'):]
        report = report[:report.index('\n}\n')]
        for words in ('slots held', 'forced takes', 'MTK_SCRATCH_FORCED', 'mtk_split_on()'):
            self.assertIn(words, report)
        # PR #2258: mesh draws in passes of their own by default only before Apple9 (M1 / M2); OOT_MESH_PASS_SPLIT forces it
        self.assertIn('v=e&&*e?atoi(e):[g_dev supportsFamily:MTLGPUFamilyApple9]?0:2;', tasks)
        # mode 2 (only where mesh and ordinary draws meet) is the M1 / M2 default; an unknown value falls back to mode 1
        self.assertIn('if(v<0||v>2)v=1;', tasks)

    def test_mode_2_counts_every_ordinary_draw(self):
        # PR #2324 review: mid-pass clears draw a triangle through rp_begin, outside draw_inner; mode 2 must see them as
        # ordinary draws too, or a clear after mesh draws would stay in their pass
        source = (NVN / 'nvn_mtl.m').read_text()
        for name in ('static void clear_quad(', 'static void clear_ds_quad(', 'static void draw_inner(const p_draw *dw, const p_draw_idx *di) {'):
            with self.subTest(function=name):
                body = source[source.index(name):]
                body = body[:body.index('rp_begin()') if 'clear' in name else body.index('\n}\n')]
                self.assertIn('mtk_pass_plain_draw();', body)


if __name__ == '__main__':
    unittest.main()
