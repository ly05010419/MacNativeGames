"""Every thread's CPU over a span (games/totk/runtime/thread_cpu.h; "flag thread_cpu <seconds>" in threads.c; user
2026-12-11: "记录清楚 cpu gpu 各种成本 详细记录 … 很清楚 成本在哪"), run on tests/thread_cpu_probe.c, where threads burn a
known CPU time by their own CPU clock between the two snapshots:

- each is reported with that time, by its own name or by what the caller names it (a game thread, with its detail);
- a thread started inside the span counts all of its time, one gone before its end none (and is counted as gone);
- the first line has the span, all threads' time, the game threads' and the rest's; the groups go from the busiest down;
- threads.c answers the flag on a helper thread of its own and names the guest threads by entry, priority and core."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
HEAD = re.compile(r'\[thread-cpu\] over ([\d.]+) s: all threads ([\d.]+) s CPU = ([\d.]+) cores; '
                  r'game threads ([\d.]+) s = ([\d.]+) cores; the rest ([\d.]+) s = ([\d.]+) cores; '
                  r'(\d+) threads, (\d+) new in the span, (\d+) gone')
GROUP = re.compile(r'\[thread-cpu\] group +([\d.]+) cores +([\d.]+) s +(\d+) threads?: (.*)$')
THREAD = re.compile(r'\[thread-cpu\] thread +([\d.]+) cores +([\d.]+) s +id (\d+): (.*)$')


class ThreadCpuReport(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the probe')
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'thread-cpu-probe'
            build = subprocess.run([compiler, '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-I' + str(TOTK / 'runtime'),
                                    str(ROOT / 'tests/thread_cpu_probe.c'), '-o', str(exe)], capture_output=True, text=True)
            if build.returncode:
                raise AssertionError(build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        if run.returncode:
            raise AssertionError(run.stdout + run.stderr)
        cls.out = run.stdout
        lines = cls.out.splitlines()
        cls.head = next((m for m in map(HEAD.search, lines) if m), None)
        cls.groups = [(m.group(4), float(m.group(2)), int(m.group(3))) for m in map(GROUP.search, lines) if m]
        cls.threads = [(m.group(4), float(m.group(2))) for m in map(THREAD.search, lines) if m]

    def group(self, name):
        found = [g for g in self.groups if g[0] == name]
        self.assertEqual(len(found), 1, f'{name} in\n{self.out}')
        return found[0]

    def test_threads_by_name_with_their_time(self):
        for name, burnt in (('probe-a', 0.300), ('probe-b', 0.150), ('probe-new', 0.100)):
            _, seconds, threads = self.group(name)
            self.assertEqual(threads, 1)
            self.assertGreaterEqual(seconds, burnt - 0.002, name)
            self.assertLess(seconds, burnt + 0.08, name)

    def test_a_thread_the_caller_names_is_a_game_thread(self):
        _, seconds, _ = self.group('game entry main+0x1234, priority 44')
        self.assertGreaterEqual(seconds, 0.198)
        self.assertLess(seconds, 0.28)
        self.assertIsNotNone(self.head, self.out)
        self.assertAlmostEqual(float(self.head.group(4)), seconds, delta=0.0015)
        rows = [t for t in self.threads if t[0].startswith('game entry main+0x1234')]
        self.assertEqual(len(rows), 1, self.out)
        self.assertIn('(handle 0x1001, ideal core 0)', rows[0][0])

    def test_first_line_adds_up(self):
        self.assertIsNotNone(self.head, self.out)
        span, total, cores, game, _, rest, _, threads, new, gone = (float(x) for x in self.head.groups())
        self.assertGreaterEqual(span, 0.3)
        self.assertAlmostEqual(total, game + rest, delta=0.0015)
        self.assertAlmostEqual(cores, total / span, delta=0.01)
        self.assertGreaterEqual(total, 0.3 + 0.15 + 0.2 + 0.1)
        self.assertGreaterEqual(threads, 5)
        self.assertGreaterEqual(new, 1)
        self.assertGreaterEqual(gone, 1)

    def test_a_thread_gone_in_the_span_is_not_counted(self):
        self.assertFalse([g for g in self.groups if g[0] == 'probe-gone'], self.out)

    def test_groups_from_the_busiest_down(self):
        seconds = [g[1] for g in self.groups]
        self.assertEqual(seconds, sorted(seconds, reverse=True), self.out)
        self.assertEqual(self.groups[0][0], 'probe-a', self.out)

    def test_the_sdk_accessors_give_the_name_offsets(self):
        """1.4.3's GetThreadNamePointer (ldr x0, [x0, #0x1a0]; ret) and GetCurrentThread (the rewriter's branch for the
        TLR read, ldr x0, [x8, #0x1f8]; ret); other registers, no ret or a 32-bit load are not read as them."""
        m = re.search(r'\[probe\] name (-?\d+), current (-?\d+), tlr read (\d) (\d) (\d), other register (-?\d+), '
                      r'no ret (-?\d+), 32-bit load (-?\d+)', self.out)
        self.assertIsNotNone(m, self.out)
        self.assertEqual([int(x) for x in m.groups()], [0x1a0, 0x1f8, 1, 1, 0, -1, -1, -1])

    def test_a_name_is_printable_and_ended(self):
        m = re.search(r'\[probe\] names (\d+) (\d+) (\d+) (\d+)', self.out)
        self.assertIsNotNone(m, self.out)
        self.assertEqual([int(x) for x in m.groups()], [len('GraphicsWorker'), 0, 0, 0])

    def test_threads_c_answers_the_flag_and_names_guest_threads(self):
        source = (TOTK / 'runtime/threads.c').read_text()
        self.assertIn('#include "thread_cpu.h"', source)
        flag = source[source.index('int runtime_thread_flag('):]
        flag = flag[:flag.index('\n}\n')]
        self.assertIn('"thread_cpu"', flag)
        self.assertIn('thread_cpu_start(', flag)
        start = source[source.index('static void thread_cpu_start(int seconds) {'):]
        self.assertIn('pthread_create(', start[:start.index('\n}\n')])
        describe = source[source.index('static int guest_thread_describe('):]
        describe = describe[:describe.index('\n}\n')]
        for word in ('mport', 'name', 'prio', 'core'):
            self.assertIn(word, describe)
        # the offsets come from the SDK's own accessors, the name is checked before it is used
        for word in ('"_ZN2nn2os16GetCurrentThreadEv"', '"_ZN2nn2os20GetThreadNamePointerEPKNS0_10ThreadTypeE"',
                     'tcpu_tlr_read(', 'tcpu_ldr_ret(', 'tcpu_name_ok(', 'mach_vm_read_overwrite('):
            self.assertIn(word, source)


if __name__ == '__main__':
    unittest.main()
