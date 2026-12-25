"""Three rules of the Switch's kernel, in every game: they were put right for Tears of the Kingdom in October (dab728ae), and
fourteen ports still had the old ones.

- A system event that the game destroys and makes again at the same address is a new event. The services keep a table: the
  game's SystemEvent, by its address, and the handle of the kernel event behind it. The ports never took an entry out: no
  kernel event was made for the new one, and a signal went to whatever event had taken the closed handle's number, or
  stopped the game.
- SignalToAddress that wakes every waiter and changes the number by how many wait writes value - 2; they wrote value - 1, a
  number the Switch never leaves there (the author of Dave the Diver's port had put that right in it alone, #2545).
- A signal wakes only the threads that wait on that object; they woke every waiting thread, which looked and slept again.

Now each of the three is written once for all the games of shared/runtime/threads.c. tests/system_event_bind.c (the three
rules) and tests/thread_probe.c (threads, events, priorities and closed handles) are built here with each game's own threads.c
and that game's switches. They used to be run by hand, `make probe-system-event` and `make probe-thread`; both had long
stopped linking. macOS on Apple silicon with clang."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import os
import platform
import re
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_file_handles import GAMES, GENERATED, includes, runtimes  # noqa: E402
from test_writeback_pool_end import ALSO, MISSING, clang, stand_ins  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
PROBES = {ROOT / 'tests/system_event_bind.c': ('decoy', 'bind', 'wake', 'arbiter'), ROOT / 'tests/thread_probe.c': ('threads',)}
SECONDS = 60   # a run takes less than a second


def games():
    """[(name, its folder, clang switches)] for every game with a scheduler."""
    every = runtimes() + [(name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *defines]) for name, defines in ALSO.items()]
    return [game for game in every if (game[1] / 'runtime/threads.c').exists()]


def built(game, out):
    """({part: its program}, '') or ({}, clang's output): the probes on that game's scheduler."""
    _, folder, defines = game
    for header, text in GENERATED.items():
        (out / header).write_text(text)
    switches = ['-std=gnu11', '-O1', '-w', *map(str, defines), *includes(folder), f'-I{out}']
    sources = [folder / 'runtime/threads.c', folder / 'runtime/thread_enter.S', *PROBES]
    for source in sources:
        made = clang(*switches, '-c', source, '-o', out / f'{source.stem}.o')
        if made.returncode:
            return {}, f'{source.name}: {made.stderr[-1500:]}'
    programs = {}
    for probe, parts in PROBES.items():
        exe, rest = out / f'{probe.stem}.program', out / f'{probe.stem}-rest'
        objects = [out / f'{source.stem}.o' for source in (*sources[:2], probe)]
        missing = set(MISSING.findall(clang(*objects, '-o', exe).stderr))
        rest.with_suffix('.s').write_text(stand_ins(missing, objects))
        clang('-c', rest.with_suffix('.s'), '-o', rest.with_suffix('.o'))
        linked = clang(*objects, rest.with_suffix('.o'), '-o', exe)
        if linked.returncode:
            return {}, linked.stderr[-1500:]
        programs.update({part: exe for part in parts})
    return programs, ''


def ran(exe, part):
    """(exit code, or None when it had to be stopped; what it printed)"""
    env = {k: v for k, v in os.environ.items() if not k.startswith(('TOTK_', 'PSV_', 'MNG_'))}
    try:
        run = subprocess.run([str(exe), part], capture_output=True, text=True, errors='replace', stdin=subprocess.DEVNULL,
                             timeout=SECONDS, env={**env, 'HOME': str(exe.parent)})
    except subprocess.TimeoutExpired as late:
        return None, (late.stdout or b'').decode(errors='replace') + (late.stderr or b'').decode(errors='replace')
    return run.returncode, run.stdout + run.stderr


def tried(game):
    """(name, clang's output, {part: how it went})"""
    with tempfile.TemporaryDirectory() as out:
        programs, said = built(game, Path(out))
        return game[0], said, {part: ran(exe, part) for part, exe in programs.items()}


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the runtimes are for Apple silicon')
class KernelRulesInEveryGame(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as pool:
            cls.results = list(pool.map(tried, games()))

    def each(self, part, check):
        for name, said, parts in self.results:
            with self.subTest(game=name):
                self.assertEqual(said, '')
                code, output = parts[part]
                self.assertEqual(code, 0, 'it never came to an end' if code is None else output[-1500:])
                check(output)

    def test_every_game_is_here(self):
        self.assertGreater(len(self.results), 38)

    def test_threads_events_priorities_and_closed_handles(self):
        self.each('threads', lambda output: self.assertIn('"status":"pass","native_threads":32,"events":32', output))

    def test_the_event_that_took_the_old_handle_is_never_signalled(self):
        self.each('decoy', lambda output: self.assertIn('"status":"pass","part":"decoy"', output))

    def test_every_event_made_again_is_a_new_kernel_event(self):
        def whole(output):
            told = json.loads(next(line for line in output.splitlines() if line.startswith('{"part":"bind"')))
            self.assertEqual(told['creates'], 2 * told['rounds'])
            self.assertGreaterEqual(told['rounds'], 2000)
        self.each('bind', whole)

    def test_a_signal_wakes_only_the_threads_that_wait_on_that_object(self):
        self.each('wake', lambda output: self.assertIn('"status":"pass","part":"wake"', output))

    def test_signal_to_address_writes_the_kernels_value(self):
        self.each('arbiter', lambda output: self.assertIn('"status":"pass","part":"arbiter"', output))

    def test_each_rule_is_written_once_in_the_shared_scheduler(self):
        """The ports had the table in twelve places and the wake-up in six, and only some of them were cured."""
        text = (ROOT / 'shared/runtime/threads.c').read_text()
        for one in (r'^static struct \{ void \*ev; uint32_t wh; uint64_t id; \} g_se\[', r'^static void se_unbind\(', r'^void hle_bind_system_event\(',
                    r'^void hle_signal_system_event\(', r'^static void wake_sync_waiters\(', r'^static int32_t signal_value\('):
            self.assertEqual(len(re.findall(one, text, re.M)), 1, one)
        wakes = text[text.index('\nstatic void wake_sync_waiters('):]
        self.assertNotIn('#', wakes[:wakes.index('\n}\n')])
        signals = re.findall(r'case 0x35: \{(.*?)return 1;', text, re.S)
        self.assertGreater(len(signals), 10)
        for signal in signals:
            self.assertEqual((signal.count('nv = '), signal.count('nv = signal_value(type, val, cnt, nw);')), (1, 1), signal[:400])
        closes = re.findall(r'case 0x16: \{(.*?)return 1;', text, re.S)
        self.assertGreater(len(closes), 10)
        for close in closes:
            self.assertEqual(close.count('if (g_h[i].type == O_EVENT_W) se_unbind((uint32_t)regs[0]);'), 1, close[:400])


if __name__ == '__main__':
    unittest.main()
