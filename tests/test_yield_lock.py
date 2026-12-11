"""A yield takes the scheduler lock G only when a thread waits for a core (threads.c yield_takes_lock; user 2026-12-11:
"之后做“让出不拿全局锁”，这会改到所有游戏共用的运行时"). Horizon's yield hands the core to a waiting thread of equal or
higher priority and does nothing when none waits; the games' workers poll with runs of yields, and each took G.

- every scheduler copy (shared/runtime/threads.c and each game's own) takes G in its yield only behind yield_takes_lock,
  Ocarina of Time behind its yield_fast bit 1, which is on by default;
- yield_takes_lock, compiled from each copy, answers 1 only while a thread is queued for a core, and always with
  TOTK_YIELD_LOCK=1 (the old way, to compare); the scheduler copies that take flags also take "flag yield_lock"."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ANCHOR = '// Horizon yield: hand the core to a waiting thread of equal or higher priority'


def copies():
    """Each scheduler source once (the games' links to the shared one are the shared one)."""
    seen, out = set(), []
    for path in [ROOT / 'shared/runtime/threads.c'] + sorted(ROOT.glob('games/*/runtime/threads.c')):
        real = path.resolve()
        if real in seen or ANCHOR not in real.read_text(encoding='utf-8'):
            continue
        seen.add(real)
        out.append(path)
    return out


def helper(text):
    """g_yield_lock and yield_takes_lock as one piece of C, from their definitions to the function's closing brace."""
    start = text.index('static int g_yield_lock = -1;')
    end = text.index('\n}\n', text.index('static int yield_takes_lock(void) {', start)) + 3
    return text[start:end]


HARNESS = r'''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct thr thr_t;
struct thr { int unused; };
static thr_t *g_core_wait;
%s
int main(int argc, char **argv) {
    thr_t waiter;
    int every = argc > 1;
    (void)argv;
    if (yield_takes_lock() != every) return 1;   /* nobody waits for a core: no lock, unless every yield takes it */
    g_core_wait = &waiter;
    if (!yield_takes_lock()) return 2;           /* a thread waits: the yield takes the lock to hand the core over */
    g_core_wait = NULL;
    if (yield_takes_lock() != every) return 3;
    return 0;
}
'''


class YieldTakesTheLockOnlyForAWaiter(unittest.TestCase):
    def test_every_copy_is_checked(self):
        names = {p.relative_to(ROOT).as_posix() for p in copies()}
        self.assertIn('shared/runtime/threads.c', names)
        self.assertIn('games/oot/runtime/threads.c', names)
        self.assertGreaterEqual(len(names), 22, sorted(names))

    def test_the_yield_takes_the_lock_behind_the_look(self):
        for path in copies():
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                text = path.read_text(encoding='utf-8')
                self.assertEqual(text.count(ANCHOR), 1)
                at = text.index(ANCHOR)
                block = text[text.rindex('\n', 0, at) + 1:text.index('pthread_mutex_unlock(&G);', at)]
                if path.parts[-3] == 'oot':
                    self.assertIn('if (!(fast & 1) || __atomic_load_n(&g_core_wait, __ATOMIC_RELAXED)) {', text[at - 400:at])
                    self.assertRegex(text, r'static _Atomic int g_yield_fast = 1;')
                    continue
                look = block.index('if (yield_takes_lock()) {')
                self.assertLess(look, block.index('pthread_mutex_lock(&G);'), 'the lock is taken before the look')
                self.assertNotIn('pthread_mutex_lock(&G);', block[:look])

    def test_the_look_answers_for_a_waiter_only(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        pieces = {}
        for path in copies():
            if path.parts[-3] != 'oot':
                pieces.setdefault(helper(path.read_text(encoding='utf-8')), []).append(path.relative_to(ROOT).as_posix())
        self.assertEqual(len(pieces), 1, 'the copies of yield_takes_lock differ: ' + str(list(pieces.values())))
        with tempfile.TemporaryDirectory() as directory:
            source, exe = Path(directory) / 'look.c', Path(directory) / 'look'
            source.write_text(HARNESS % next(iter(pieces)), encoding='utf-8')
            build = subprocess.run([compiler, '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', str(source), '-o', str(exe)],
                                   capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            for env, args, code in (({}, [], 0), ({'TOTK_YIELD_LOCK': '0'}, [], 0), ({'TOTK_YIELD_LOCK': '1'}, ['every'], 0)):
                with self.subTest(env=env):
                    run = subprocess.run([str(exe)] + args, env=env, capture_output=True, text=True, timeout=30)
                    self.assertEqual(run.returncode, code, run.stdout + run.stderr)
            run = subprocess.run([str(exe)], env={'TOTK_YIELD_LOCK': '1'}, capture_output=True, text=True, timeout=30)
            self.assertNotEqual(run.returncode, 0, 'TOTK_YIELD_LOCK=1 did not make every yield take the lock')

    def test_the_flag_switches_it_where_the_scheduler_takes_flags(self):
        for path in copies():
            text = path.read_text(encoding='utf-8')
            if 'int runtime_thread_flag(' not in text:
                continue
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                body = text[text.index('int runtime_thread_flag('):]
                body = body[:body.index('\n}\n')]
                self.assertRegex(body, r'if \(!strcmp\(name, "yield_lock"\)\) \{[^}]*__atomic_store_n\(&g_yield_lock, v != 0,')


if __name__ == '__main__':
    unittest.main()
