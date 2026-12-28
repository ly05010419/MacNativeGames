"""Behavioral coverage for pause coordinator state machine, runtime/threads.c pause barrier, and TK2 pause subsystems."""
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
INCLUDE = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'
RUNTIME = ROOT / 'games/totk/runtime'


class PauseStateTests(unittest.TestCase):
    def test_pause_state_transitions(self):
        compiler = shutil.which('clang') or shutil.which('cc')
        if not compiler:
            self.skipTest('C compiler required')
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / 'pause-state'
            build = subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                                    '-fsanitize=undefined', '-fno-sanitize-recover=all',
                                    str(ROOT / 'tests/test_pause_state.c'), '-o', str(binary)],
                                   capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=5)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('pass: pause state', run.stdout)

    @unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'native Apple scheduler')
    def test_threads_pause_barrier_all_games(self):
        variants = (
            ['-DGAME_TOTK_RT=1'],
            ['-DGAME_TOTK_RT=1', '-DGAME_BOTW=1'],
            ['-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1'],
            ['-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1'],
        )
        for defines in variants:
            with self.subTest(defines=defines), tempfile.TemporaryDirectory() as folder:
                binary = Path(folder) / 'threads-pause'
                build = subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                                        '-I' + str(INCLUDE), *defines, '-Wl,-dead_strip',
                                        str(ROOT / 'tests/test_threads_pause.c'), '-o', str(binary)],
                                       capture_output=True, text=True, timeout=60)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                for mode in ('0', '1', '2', '3', '4', '5', '6', '7'):
                    run = subprocess.run([str(binary), mode], capture_output=True, text=True, timeout=15)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertIn('pass:', run.stdout)

    @unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'native Apple runtime')
    def test_tk2_pause_clock_and_audio_subsystems(self):
        with tempfile.TemporaryDirectory() as folder:
            clock_obj = Path(folder) / 'guest_clock.o'
            time_obj = Path(folder) / 'time_host.o'
            binary = Path(folder) / 'tk2-pause-subsystems'
            # Extract the real guest-clock functions from loader.c by compiling loader.c with -Dmain=loader_main,
            # or linking a tiny shim; here we compile time_host.c + a small loader-clock harness cleanly.
            loader_src = (RUNTIME / 'loader.c').read_text()
            start = loader_src.index('static mach_timebase_info_data_t g_host_tb;')
            end = loader_src.index('uint64_t runtime_now_ns(void)')
            clock_c = Path(folder) / 'guest_clock.c'
            clock_c.write_text(
                '#include <mach/mach_time.h>\n'
                '#include <pthread.h>\n'
                '#include <stdatomic.h>\n'
                '#include <stdint.h>\n'
                + loader_src[start:end]
                + 'uint64_t runtime_now_ns(void) { return host_abs_ns(); }\n'
                + 'static _Atomic int g_mock_paused;\n'
                + 'void test_set_mock_paused(int on) { atomic_store_explicit(&g_mock_paused, on != 0, memory_order_release); }\n'
                + 'int runtime_threads_is_paused(void) { return atomic_load_explicit(&g_mock_paused, memory_order_acquire); }\n'
            )
            common = ['xcrun', 'clang', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                      '-Wno-deprecated-declarations', '-DGAME_TOTK_RT=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1',
                      '-I' + str(INCLUDE), '-I' + str(RUNTIME)]
            for src, out in ((clock_c, clock_obj), (RUNTIME / 'time_host.c', time_obj)):
                res = subprocess.run([*common, '-c', str(src), '-o', str(out)], capture_output=True, text=True, timeout=60)
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
            build = subprocess.run([*common, str(ROOT / 'tests/test_tk2_pause_subsystems.c'),
                                    str(clock_obj), str(time_obj),
                                    str(RUNTIME / 'audio_effects.c'), str(RUNTIME / 'audio_reverb.c'),
                                    '-framework', 'AudioToolbox', '-framework', 'CoreAudio', '-framework', 'CoreFoundation',
                                    '-Wl,-dead_strip', '-o', str(binary)],
                                   capture_output=True, text=True, timeout=60)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('pass: tk2 guest clock freeze', run.stdout)
            self.assertIn('pass: ns2_audio_out AudioQueue pause', run.stdout)
            self.assertIn('pass: audio_renderer thread freeze', run.stdout)


if __name__ == '__main__':
    unittest.main()
