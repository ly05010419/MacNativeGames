"""A crash of a game thread ends the game, in every game, and leaves a whole report.

Pokemon Legends: Arceus did neither. Its crash handler lists every guest thread, and for each one that runs it stops the
thread, reads its registers and lets it go on; it did so to the crashed thread too, which is the one that runs the handler,
so nobody let it go on. The picture stood still until the player closed the window (reports 411 and 416: a click on the close
button; 971 and 973: a kill), and after a forced quit the report had nothing at all below "--- crash ---" (615, 616, 969,
1291, 1294). Breath of the Wild had been cured of the same in October, behind its own GAME_BOTW.

Each game's real crash handler and thread list (its own loader.c and threads.c, with that game's switches) are built into a
program with two guest threads: one runs, the other crashes, or asks for the list. macOS on Apple silicon with clang."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import re
import signal
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_file_handles import GAMES, GENERATED, game_define, includes, runtimes  # noqa: E402
from test_writeback_pool_end import ALSO, MISSING, clang, stand_ins  # noqa: E402

CRASHED = 128 + signal.SIGSEGV
SECONDS = 30   # a crash takes a few tens of milliseconds, the list 60 ms for each thread that runs

#: What a port's build writes from the player's game, for a program without one.
TABLES = {**GENERATED, 'runtime_tables.h': '''static Module modules[] = {{.name = "main"}};
#define PROBE_PLT 0ULL
#define PROBE_SLOT 0ULL
#define NPDM_MAIN_PRIORITY 44
#define NPDM_DEFAULT_CORE 0
#define GAME_TITLE_ID 0ULL
#define GAME_MAIN_STACK_SIZE 0x100000u
#define GUEST_STDNULL_DEVOPTAB 0ULL
static const uint64_t module_fini[1];
'''}

PROGRAM = r'''
#define main loader_main
#define runtime_thread_init loader_thread_init   /* sets up what the game's own code needs; these threads run C */
#include "LOADER"
#undef main
#undef runtime_thread_init
void runtime_thread_init(void) {}
uint32_t svc_thread_main_init(void);
int svc_thread(int number, uint64_t *registers);
void runtime_dump_threads(void);
static volatile int other_runs;
static const char *what;
static void call(int number, uint64_t *r) {
    if (svc_thread(number, r) != 1 || (number != 0xb && (uint32_t)r[0])) { fprintf(stderr, "call %#x refused: %#llx\n", number, (unsigned long long)r[0]); _exit(3); }
}
static void start(void (*entry)(uint64_t), int core) {   /* CreateThread and StartThread, as a game does */
    enum { STACK = 2 << 20 }; uint8_t *stack = mmap(NULL, STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    uint64_t r[31] = {0, (uintptr_t)entry, 0, (uintptr_t)stack + STACK, 44, (uint64_t)core};
    call(0x08, r); r[0] = (uint32_t)r[1]; call(0x09, r);
}
static void rest(uint64_t ns) { uint64_t r[31] = {ns}; call(0x0b, r); }   /* SleepThread */
static void other_thread(uint64_t unused) { (void)unused; other_runs = 1; for (;;) __asm__ volatile("yield"); }
static void game_thread(uint64_t unused) {
    (void)unused;
    if (!strcmp(what, "list")) { runtime_dump_threads(); fprintf(stderr, "the list came back\n"); mng__exit(0, "exit-test", "the list came back"); }
    __asm__ volatile("str wzr, [%0]" :: "r"((uintptr_t)0x10));
}
int main(int argc, char **argv) {
    what = argc > 1 ? argv[1] : "";
    struct sigaction a = {0}; a.sa_sigaction = crash; a.sa_flags = SA_SIGINFO | SA_ONSTACK; sigemptyset(&a.sa_mask);   /* as main() above */
    crash_log_start(); sigaction(SIGSEGV, &a, NULL); sigaction(SIGBUS, &a, NULL);
    svc_thread_main_init();
    start(other_thread, 1); while (!other_runs) rest(1000000);
    start(game_thread, 2); for (;;) rest(1000000000);
}
'''


def games():
    """[(name, its folder, clang switches)] for every game with a loader and a scheduler."""
    every = runtimes() + [(name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *defines]) for name, defines in ALSO.items()]
    every.append(('mj2013', GAMES / 'mj2013', game_define('mj2013')))   # a program written with libnx: a loader of its own
    return [game for game in every if all((game[1] / 'runtime' / name).exists() for name in ('loader.c', 'threads.c'))]


def built(game, out):
    """(program, '') or (None, clang's output): that game's handler and list, the rest of its runtime answering nothing."""
    _, folder, defines = game
    for header, text in TABLES.items():
        (out / header).write_text(text)
    (out / 'program.c').write_text(PROGRAM.replace('LOADER', str(folder / 'runtime/loader.c')))
    switches = ['-std=gnu11', '-O0', '-w', *map(str, defines), *includes(folder), f"-I{folder / 'runtime'}", f'-I{out}']
    objects = []
    for source in (out / 'program.c', folder / 'runtime/threads.c', folder / 'runtime/thread_enter.S'):
        objects.append(out / f'{source.stem}.o')
        made = clang(*switches, '-c', source, '-o', objects[-1])
        if made.returncode:
            return None, f'{source.name}: {made.stderr[-1500:]}'
    exe = out / 'program'
    missing = set(MISSING.findall(clang(*objects, '-o', exe).stderr))
    (out / 'rest.s').write_text(stand_ins(missing, objects))
    clang('-c', out / 'rest.s', '-o', out / 'rest.o')
    linked = clang(*objects, out / 'rest.o', '-o', exe)
    return (None, linked.stderr[-1500:]) if linked.returncode else (exe, '')


def ran(exe, out, *what, **more):
    """(exit code, or None when it had to be stopped; the log; the crash report) of a run with its output in a log, as a
    player's Arceus runs."""
    home = out / ('home-' + '-'.join([*what, *more]) or 'home')
    home.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(('TOTK_', 'PSV_', 'MNG_'))}
    log = home / 'game.log'
    with open(log, 'w') as f:
        process = subprocess.Popen([str(exe), *what], stdout=f, stderr=f, stdin=subprocess.DEVNULL, cwd=home,
                                   env={**env, 'HOME': str(home), 'TOTK_SLOT_OWNER': 'claude', **more})
        try:
            code = process.wait(SECONDS)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            code = None
    reports = sorted((home / 'Library/Logs/MacNativeGames/crashes').glob('*.txt'))
    return code, log.read_text(errors='replace'), reports[0].read_text(errors='replace') if reports else ''


def tried(game):
    """(name, clang's output, {what was done: how it went})"""
    with tempfile.TemporaryDirectory() as out:
        out = Path(out)
        exe, said = built(game, out)
        if exe is None:
            return game[0], said, {}
        return game[0], '', {'crash': ran(exe, out, 'crash'), 'list': ran(exe, out, 'list'),
                             'crash with the list': ran(exe, out, 'crash', TOTK_CRASH_THREADS='1')}


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the runtimes are for Apple silicon')
class ACrashEndsTheGame(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as pool:
            cls.results = list(pool.map(tried, games()))

    def each(self, what, check):
        for name, said, runs in self.results:
            with self.subTest(game=name):
                self.assertEqual(said, '')
                check(*runs[what])

    def test_every_game_is_here(self):
        self.assertGreater(len(self.results), 38)

    def whole(self, code, log, report):
        self.assertEqual(code, CRASHED, 'the game stayed on the screen' if code is None else log[-1500:])
        _, _, crash = report.partition('--- crash ---\n')
        self.assertRegex(crash, r'signal=0x0*b\n')
        self.assertRegex(crash, r'fault=0x0*10\n')
        self.assertIn('--- memory ---\n', crash)
        self.assertRegex(crash.splitlines()[-1], r'^\[exit\] exit-crash \(code 139\)')

    def test_a_crash_ends_the_game_and_its_report_is_whole(self):
        self.each('crash', self.whole)

    def test_a_crash_with_the_thread_list_on_does_too(self):
        self.each('crash with the list', self.whole)

    def test_a_game_thread_that_asks_for_the_list_goes_on(self):
        def goes_on(code, log, _):
            self.assertEqual(code, 0, 'the thread that asked never came back' if code is None else log[-1500:])
            self.assertIn('the list came back', log)
            looked_at = re.findall(r'live h=(0x[0-9a-f]+)', log)   # the main thread and the other one, not the one that asks
            self.assertEqual((len(looked_at), len(set(looked_at)), log.count('live pc=')), (2, 2, 6), log[-1500:])
        self.each('list', goes_on)

    def test_a_crash_handler_takes_no_lock_of_ours(self):
        """No stdio and no thread list in a crash handler, but for the settings that ask for them (TOTK_CRASH_...)."""
        loaders = {(folder / 'runtime/loader.c').resolve() for _, folder, _ in games()}
        found = 0
        for loader in sorted(loaders):
            text = loader.read_text()
            for start in re.finditer(r'^static void crash\(int num', text, re.M):
                found += 1
                body = text[start.start():text.index('mng_exit_signal(', start.start())]
                body = body[body.index('crash_log_begin('):]
                with self.subTest(loader=str(loader.relative_to(GAMES.parent)), line=text.count('\n', 0, start.start()) + 1):
                    for line in body.splitlines():
                        if re.search(r'\b(?:f|sn|)printf\(|runtime_dump_threads\(\)', line):
                            self.assertIn('getenv("TOTK_CRASH_', line)
        self.assertGreater(found, 20)


if __name__ == '__main__':
    unittest.main()
