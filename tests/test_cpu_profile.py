"""The functions that use the CPU (shared/runtime/thread_cpu.h cprof_*; "flag cpu_profile <seconds>" in threads.c; user
2026-12-11: "记录清楚 cpu gpu 各种成本 详细记录 … 很清楚 成本在哪"), run on tests/cpu_profile_probe.c for 1.5 s, a
round every millisecond on average, the sampler reading the clock between rounds:

- a thread that spins is sampled for its exact time, all of it in the function it spins in; threads busy half the time
  (on a timer) likewise, mostly in their function; a blocked thread never (the times are checked when the spinning
  thread had its core: on a busy Mac a thread ready for a core counts as on one);
- the stacks file has every stack root first after its thread group, its counts add up to each group's samples, and a
  deep stack keeps its first CPROF_DEPTH frames;
- the frame walk: up, a few steps down or far up (where hle_stack.S links the host stack to the guest's), a loop, a
  misaligned or unmapped record, a recursion's repeated return address, the lr read before, a zero return address, the
  depth cap; a return address is named by the call
  before it; code in no image is named by where() as the game's code in its module; the jumps into libraries
  (__stubs, no symbols) by their section, not by the function dladdr finds before them;
- a sampler on a timer says that its numbers over-count the threads that sleep on timers;
- threads.c answers the flag on a helper thread of its own, with thread_cpu's snapshots, groups and busy flag."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'shared/runtime/thread_cpu.h'
HEAD = re.compile(r'\[cpu-profile\] over ([\d.]+) s, a round every ([\d.]+) ms on average \((\d+) rounds\): all threads '
                  r'([\d.]+) cores, sampled ([\d.]+) cores in (\d+) samples, (\d+) stacks; the sampler ([\d.]+) cores '
                  r'\(([^)]*)\); (\d+) samples not kept \(table full\), (\d+) threads not stopped, (\d+) samples of '
                  r'threads gone by the end')
GROUP = re.compile(r'\[cpu-profile\] group +([\d.]+) cores, sampled +([\d.]+) cores \( *(\d+)%\), +(\d+) threads?: (.*)$')
FUNC = re.compile(r'\[cpu-profile\] +([\d.]+)% (.*)$')
GROUP_LINE = re.compile(r'# group ([\d.]+) s CPU, (\d+) samples: (.*)$')
SPAN_S, ROUND_US = 1.5, 1000
SLEEP = 'libsystem_kernel.dylib`__semwait_signal'   # where the half-busy threads wait for their timer


def build(directory):
    compiler = shutil.which('cc') or shutil.which('clang')
    if not compiler:
        raise unittest.SkipTest('A C compiler is required for the probe')
    exe = Path(directory) / 'cpu-profile-probe'
    made = subprocess.run([compiler, '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-I' + str(HEADER.parent),
                           str(ROOT / 'tests/cpu_profile_probe.c'), '-o', str(exe)], capture_output=True, text=True)
    if made.returncode:
        raise AssertionError(made.stdout + made.stderr)
    return exe


def run(exe, directory, seconds, wait):
    stacks = Path(directory) / f'stacks-{wait}.txt'
    done = subprocess.run([str(exe), str(stacks), str(seconds), str(ROUND_US), wait], capture_output=True, text=True,
                          timeout=60)
    if done.returncode:
        raise AssertionError(done.stdout + done.stderr)
    return done.stdout, stacks.read_text()


def report(out):
    """{group: (exact cores, sampled cores, [(share, function)])} and the first line's match."""
    groups, current = {}, None
    for line in out.splitlines():
        g = GROUP.search(line)
        if g:
            current = groups[g.group(5)] = (float(g.group(1)), float(g.group(2)), [])
            continue
        f = FUNC.search(line)
        if f and current is not None:
            current[2].append((float(f.group(1)), f.group(2)))
    return groups, next((m for m in map(HEAD.search, out.splitlines()) if m), None)


def folded(text):
    """[(group, frames root first, count)] and {group: samples} from the stacks file."""
    stacks, samples = [], {}
    for line in text.splitlines():
        g = GROUP_LINE.match(line)
        if g:
            samples[g.group(3)] = int(g.group(2))
        elif line and not line.startswith('#'):
            stack, count = line.rsplit(' ', 1)
            parts = stack.split(';')
            stacks.append((parts[0], parts[1:], int(count)))
    return stacks, samples


class CpuProfile(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as directory:
            exe = build(directory)
            cls.out, cls.stacks_text = run(exe, directory, SPAN_S, 'spin')
            cls.sleep_out, _ = run(exe, directory, 0.3, 'sleep')
        cls.groups, cls.head = report(cls.out)
        cls.stacks, cls.samples = folded(cls.stacks_text)
        cls.depth = int(re.search(r'CPROF_DEPTH = (\d+)', HEADER.read_text()).group(1))

    def group(self, name):
        self.assertIn(name, self.groups, self.out)
        return self.groups[name]

    def quiet(self):
        """The spinning thread had its core: a thread ready for a core was on one."""
        return self.group('probe-spin')[0] >= 0.9

    def test_a_spinning_thread_is_sampled_for_its_time_in_its_function(self):
        exact, sampled, functions = self.group('probe-spin')
        if self.quiet():
            self.assertGreater(sampled / exact, 0.85, self.out)
            self.assertLess(sampled / exact, 1.15, self.out)
        self.assertEqual(functions[0][1], 'cpu-profile-probe`spin_here', self.out)
        self.assertGreaterEqual(functions[0][0], 95, self.out)

    def test_threads_busy_half_the_time_are_sampled_for_their_time(self):
        for name in ('probe-half', 'probe-deep'):
            exact, sampled, functions = self.group(name)
            # Its time is judged where it had its half core. On a machine short of cores (2026-12-11 CI: 3 cores for the
            # sampler, the spinning thread and these two) it ran 0.12-0.17 of one and was sampled while waiting for one
            # too, 118-192 %: thread_cpu.h counts a thread ready for a core as on one, and the report shows both.
            if exact > 0.25 and self.quiet():
                self.assertGreater(sampled / exact, 0.75, f'{name}\n{self.out}')
                self.assertLess(sampled / exact, 1.3, f'{name}\n{self.out}')
                self.assertGreaterEqual(functions[0][0], 80, self.out)   # else its waits for a core count as the sleep's
                self.assertEqual(functions[0][1], 'cpu-profile-probe`half_here', self.out)
            # Short of a core its sleep may lead (2026-12-27 CI: 0.08 of a core, 61 % in the sleep); the rest is its own.
            busy = [f for _, f in functions if f != SLEEP]
            self.assertEqual(busy[:1], ['cpu-profile-probe`half_here'], self.out)

    def test_a_blocked_thread_is_never_sampled(self):
        self.assertEqual(self.samples.get('probe-blocked'), 0, self.stacks_text[:2000])
        self.assertFalse([s for s in self.stacks if s[0] == 'probe-blocked'])

    def test_first_line(self):
        self.assertIsNotNone(self.head, self.out)
        span, per, rounds = float(self.head.group(1)), float(self.head.group(2)), int(self.head.group(3))
        self.assertGreaterEqual(span, SPAN_S)
        self.assertGreater(rounds, SPAN_S * 1e6 / ROUND_US * 0.5)
        self.assertAlmostEqual(per, span * 1e3 / rounds, delta=0.01)
        self.assertEqual(self.head.group(9), 'waits reading the clock')
        # The sampler spins between rounds: about a core, or the share a Mac short of cores leaves it (2026-12-28 CI: 0.47,
        # 0.48). One that sleeps between them takes 0.02-0.03, as the run on a timer shows.
        asleep = next(m for m in map(HEAD.search, self.sleep_out.splitlines()) if m)
        self.assertGreater(float(self.head.group(8)), max(0.2, 4 * float(asleep.group(8))), self.out)
        self.assertEqual([int(self.head.group(i)) for i in (10, 11, 12)], [0, 0, 0], self.out)
        self.assertEqual(int(self.head.group(6)), sum(self.samples.values()), self.out)
        self.assertEqual(int(self.head.group(7)), len(self.stacks))

    def test_the_stacks_file_adds_up_root_first(self):
        by_group = {}
        for group, frames, count in self.stacks:
            self.assertIn(group, self.samples)
            by_group[group] = by_group.get(group, 0) + count
        self.assertEqual(by_group, {g: n for g, n in self.samples.items() if n}, self.stacks_text[:2000])
        spin = [s for s in self.stacks if s[0] == 'probe-spin']
        self.assertTrue(spin)
        for _, frames, _ in spin:
            self.assertEqual(frames[-1], 'cpu-profile-probe`spin_here')
            self.assertIn('cpu-profile-probe`spin_main', frames)
            self.assertTrue(frames[0].endswith('thread_start'), frames)

    def test_a_deep_stack_keeps_its_first_frames(self):
        deep = [s for s in self.stacks if s[0] == 'probe-deep']
        self.assertTrue(deep)
        for _, frames, _ in deep:
            self.assertEqual(len(frames), self.depth, frames)
            self.assertIn('cpu-profile-probe`deep_call', frames)
            self.assertNotIn('cpu-profile-probe`deep_main', frames)

    def test_the_frame_walk(self):
        m = re.search(r'\[probe\] chain (\d+): (\S+) (\S+) (\S+) (\S+)', self.out)
        self.assertIsNotNone(m, self.out)
        self.assertEqual(m.groups(), ('4', '0x1000', '0x2000', '0x3000', '0x4000'))   # one step down, the top bits off
        m = re.search(r'\[probe\] down (\d+), loop (\d+), unaligned (\d+), unmapped (\d+), repeat (\d+), lr (\d+), '
                      r'zero (\d+), capped (\d+)', self.out)
        self.assertIsNotNone(m, self.out)
        # a recursion repeats a return address (both kept); the lr already read leaves out only the first record's
        self.assertEqual([int(x) for x in m.groups()], [5, 1, 0, 0, 3, 3, 1, self.depth])

    def test_names(self):
        self.assertIn('[probe] no image: frame probe+0x10, func game code in probe, start at base 1', self.out)
        m = re.search(r'\[probe\] own: frame (\S+), start at spin_here (\d); as a return address: (\S+)', self.out)
        self.assertIsNotNone(m, self.out)
        self.assertEqual(m.group(1), 'cpu-profile-probe`spin_here')
        self.assertEqual(m.group(2), '1')
        self.assertNotEqual(m.group(3), 'cpu-profile-probe`spin_here')   # the call before it: another function

    def test_the_jumps_into_libraries_go_by_their_section(self):
        # dladdr names an address in __stubs by a function of __text before it (this Mac's toolchain) or by nothing
        # (2026-12-11 CI's: no function before __stubs; the probe says which): the profile names it by its section
        # either way, from the section's start
        self.assertRegex(self.out, r'(?m)^\[probe\] stubs: frame cpu-profile-probe`\(__stubs\), func cpu-profile-probe`\(__stubs\), '
                         r"start at the section 1, dladdr's symbol before them [01]$")

    def test_a_sampler_on_a_timer_says_what_it_over_counts(self):
        head = next((m for m in map(HEAD.search, self.sleep_out.splitlines()) if m), None)
        self.assertIsNotNone(head, self.sleep_out)
        self.assertEqual(head.group(9), 'waits on a timer: timer sleepers over-counted')

    def test_threads_c_answers_the_flag(self):
        source = (ROOT / 'shared/runtime/threads.c').read_text()
        flag = source[source.index('int runtime_thread_flag('):]
        self.assertIn('"cpu_profile")) { cpu_profile_start(v); return 1; }', flag[:flag.index('\n}\n')])
        start = source[source.index('static void cpu_profile_start(int seconds) {'):]
        start = start[:start.index('\n}\n')]
        for word in ('atomic_exchange(&g_thread_cpu_busy, 1)', 'pthread_create(', 'cpu_profile_main'):
            self.assertIn(word, start)
        main = source[source.index('static void *cpu_profile_main(void *arg) {'):]
        main = main[:main.index('\n}\n')]
        for word in ('guest_copy_take()', 'tcpu_snapshot(before, TCPU_MAX, guest_thread_describe)', 'cprof_run(',
                     'CPROF_SPIN', '"TOTK_CPU_PROFILE_US"', '"TOTK_CPU_PROFILE_WAIT"', 'atomic_store(&g_thread_cpu_busy, 0)'):
            self.assertIn(word, main)
        self.assertIn('cprof_name_with(pc, ret, frame, fn, func, un, runtime_describe_address)', source)
        self.assertIn('"TOTK_CPU_PROFILE_FILE"', source)


if __name__ == '__main__':
    unittest.main()
