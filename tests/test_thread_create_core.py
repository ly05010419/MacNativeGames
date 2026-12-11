"""A thread may be created on any of the game's own cores (user 2026-12-11: "ns2版本的王国 理论上能用6核心 cpu，ns1只能3核心
是这样吗？ 看代码 实际情况"). The games' own main.npdm (kernel capability ThreadInfo) allow cores 0-2 on the Switch and 0-5 on
the Switch 2: Tears of the Kingdom 1.4.3 0-2; its NS2 Edition, Donkey Kong Bananza, Pokopia and Ocarina of Time 0-5. The
schedulers give a Switch 2 build six virtual cores (NCORE with GAME_NS2) and tell the game so (services.c GetInfo 0:
0x3f), but CreateThread refused cores 3-5 in every build: its check came from the Switch 1 port, and a refused call left
no line in the log. Fire Emblem's copy had it right (1b18f424).

- every scheduler copy that gives the Switch 2 six cores bounds CreateThread's core by NCORE, never by 2, and logs a
  refusal;
- create_core_ok, compiled from each copy that has it, takes -3 to 5 with GAME_NS2 and -3 to 2 without."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SWITCH2 = '#ifdef GAME_NS2\n#define NCORE 6\n'
HELPER = 'static int create_core_ok(int core)'


def copies():
    """Each scheduler source that gives the Switch 2 six cores, once (the games' links to the shared one are the
    shared one)."""
    seen, out = set(), []
    for path in [ROOT / 'shared/runtime/threads.c'] + sorted(ROOT.glob('games/*/runtime/threads.c')):
        real = path.resolve()
        if real in seen:
            continue
        seen.add(real)
        if SWITCH2 in real.read_text(encoding='utf-8'):
            out.append(path)
    return out


def create_check(text):
    """CreateThread's case line and its argument check, the line after it."""
    case = text.index('case 0x08: {')
    return text[case:text.index('\n', text.index('\n', case) + 1)]


def helper(text):
    """NCORE and create_core_ok as one piece of C, from the Switch 2's NCORE to the end of create_core_ok's line."""
    start = text.index(SWITCH2)
    return text[start:text.index('\n', text.index(HELPER, start)) + 1]


HARNESS = r'''#include <stdio.h>
%s
int main(void) {
    for (int core = -3; core < NCORE; core++)
        if (!create_core_ok(core)) return 1;          /* every core of the game's own, and -3 to -1 */
    if (create_core_ok(-4) || create_core_ok(NCORE)) return 2;
    printf("%%d\n", NCORE);
    return 0;
}
'''


class ThreadsGoOnEveryCoreOfTheGame(unittest.TestCase):
    def test_every_switch2_copy_is_checked(self):
        names = {p.relative_to(ROOT).as_posix() for p in copies()}
        for name in ('shared/runtime/threads.c', 'games/oot/runtime/threads.c', 'games/fefw/runtime/threads.c'):
            self.assertIn(name, names)

    def test_create_thread_bounds_the_core_by_ncore_and_logs_a_refusal(self):
        for path in copies():
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                check = create_check(path.read_text(encoding='utf-8'))
                self.assertNotIn('(int)regs[5]>2', check, 'cores 3-5 of the Switch 2 refused')
                self.assertTrue('!create_core_ok((int)regs[5])' in check or '(int)regs[5]>=NCORE' in check, check)
                self.assertIn('LOG("CreateThread rejected:', check)

    def test_create_core_ok_takes_the_games_cores(self):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required')
        pieces = {}
        for path in copies():
            text = path.read_text(encoding='utf-8')
            if HELPER in text:
                pieces.setdefault(helper(text), []).append(path.relative_to(ROOT).as_posix())
        self.assertTrue(pieces, 'no copy has create_core_ok')
        self.assertIn('shared/runtime/threads.c', [name for names in pieces.values() for name in names])
        with tempfile.TemporaryDirectory() as directory:
            for n, (piece, names) in enumerate(pieces.items()):
                source = Path(directory) / f'core{n}.c'
                source.write_text(HARNESS % piece, encoding='utf-8')
                for flags, cores in (([], '3'), (['-DGAME_NS2=1'], '6')):
                    with self.subTest(copies=names, flags=flags):
                        exe = Path(directory) / f'core{n}{len(flags)}'
                        build = subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', *flags, str(source), '-o', str(exe)],
                                               capture_output=True, text=True)
                        self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
                        self.assertEqual((run.returncode, run.stdout.strip()), (0, cores), run.stdout + run.stderr)


if __name__ == '__main__':
    unittest.main()
