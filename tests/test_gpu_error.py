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
STOP = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/nvn_gpu_stop.h'   # what an error was, and the guard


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
            '**/gfx/nvn/nvn_gpu_*.h') if not p.is_symlink() and p.resolve() == p)
        self.assertEqual(copies, ['games/cp77/third_party/d2r_gfx/gfx/nvn/nvn_gpu_error.h',
                                  'shared/third_party/d2r_gfx/gfx/nvn/nvn_gpu_error.h', str(STOP.relative_to(ROOT))])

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

    def test_the_second_hang_in_a_row_ends_the_game(self):
        """Reports 903, 1179, 1314 and 1316 (December 2026): two errors 10 to 35 minutes apart, with normal play between
        them, ended the game as "GPU 连续超时". And report 77: Metal's timeout had OutOfMemory under it, and the stop said
        "GPU 连续超时 / 挂起"."""
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'probe'
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', f'-I{NVN}',
                                    str(ROOT / 'tests/gpu_error_probe.m'), '-framework', 'Metal', '-framework', 'Foundation',
                                    '-o', str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe), '--guard'], capture_output=True, text=True, timeout=30)
            self.assertEqual((run.returncode, run.stdout), (0, 'guard: 7 checks passed\n'), run.stderr[-900:])

    def test_a_thread_that_waits_says_why_the_work_failed(self):
        """Reports 2143, 2150 and 2151 (December 2026, Ocarina of Time on Macs with 8 GB): "descriptor input writer failed"
        and no notice, when Metal had just said that the GPU had no memory left."""
        for game in ('totk', 'cp77'):
            with self.subTest(game=game), tempfile.TemporaryDirectory() as folder:
                exe = Path(folder) / 'probe'
                build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                                        f'-I{ROOT / "games" / game / "third_party/d2r_gfx/gfx/nvn"}', str(ROOT / 'tests/gpu_error_probe.m'),
                                        '-framework', 'Metal', '-framework', 'Foundation', '-o', str(exe)],
                                       capture_output=True, text=True, timeout=120)
                self.assertEqual(build.returncode, 0, build.stderr)
                run = subprocess.run([str(exe), '--waiter'], capture_output=True, text=True, timeout=30,
                                     env={**os.environ, 'OOT_GPU_ERROR_LOG': str(Path(folder) / 'log')})
                self.assertEqual((run.returncode, run.stdout), (0, 'waiter: 4 checks passed\n'), run.stderr[-900:])

    def test_no_renderer_ends_the_game_on_the_bare_flag(self):
        files = sorted({p.resolve() for p in ROOT.glob('games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m')})
        asking = 0
        for path in files:
            text = path.read_text()
            self.assertNotRegex(text, r'if ?\(atomic_load\(&g_last_commit_error\)\) ?MDIE', path)
            asking += 'if(atomic_load(&g_last_commit_error))gpu_failure_stop(' in text
        self.assertGreater(asking, 3)

    def test_every_renderer_asks_the_one_guard(self):
        """Until December 2026 the renderers of 25 ports wrote a line for each submission the GPU failed and went on."""
        folders = [p.parent for p in sorted(ROOT.glob('games/*/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'))]
        self.assertGreater(len(folders), 30)
        for folder in folders:
            self.assertEqual((folder / STOP.name).resolve(), STOP, folder)
        commit, asks = 'uint64_t mtl_sub_commit(void) {\n', 'gpu_hang_guard(cb.error);'
        for path in sorted({(folder / 'nvn_mtl.m').resolve() for folder in folders}):
            text = path.read_text()
            self.assertNotIn('void gpu_hang_guard(', text, path)
            renderers = [part[:part.index('\n}\n')] for part in text.split(commit)[1:]]
            self.assertGreater(len(renderers), 0, path)
            for body in renderers:
                self.assertEqual(body.count(asks), 1, path)
                self.assertLess(body.index('atomic_store(&g_last_commit_error, 1);'), body.index(asks), path)

    def test_no_game_is_started_with_a_limit_on_the_gpus_memory(self):
        """Report 1313 (December 2026): Super Mario Odyssey ended 53 MB over a limit of our own, half the memory of a Mac
        with 8 GB, while it ran well. Metal says when there is none left (the guard above). TOTK_GPU_BUDGET_MB is there to
        look for a leak: set by hand, and by two scripts for developers. That no renderer has a limit unasked:
        test_writeback_pool_end.py, whose Metal has 1 TB in use."""
        found = subprocess.run(['git', 'grep', '-l', '_GPU_BUDGET_MB'], cwd=ROOT, capture_output=True, text=True).stdout.split()
        self.assertIn('games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m', found)
        self.assertEqual([p for p in found if not p.endswith(('.md', '/nvn_mtl.m')) and not p.startswith('tests/')],
                         ['games/dave/scripts/smoke_boot.py', 'games/lm3/scripts/dev/boot.sh'])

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
        source = (NVN / 'nvn_mtl.m').read_text()   # that the guard asks for the details before it ends the game: gpu_error_probe.m
        self.assertLess(source.index('#define GPU_HANG_DETAILS(n) do { mtk_ring_dump(); if ((n) == 1) mtk_scratch_hang_report(); } while (0)'),
                        source.index('#include "nvn_gpu_error.h"'))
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
