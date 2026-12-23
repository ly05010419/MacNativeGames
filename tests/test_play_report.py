"""Play reports (nn::prepo), in every game: the library in the game's files builds them, the runtime keeps them on this Mac.

PlayReport, Array and Struct write a report into the game's own buffer and call no service. Until 2026-12-22 sixteen games
had half of them replaced: a constructor and a SetBuffer that did nothing next to the library's own Add and Clear, which then
read and wrote through a buffer pointer nobody had set (players' reports: Ocarina of Time at a treasure chest, 945 and 1102;
Pokemon Legends: Arceus, 411, 416, 971 and 973). What does ask the console's prepo service is answered by
shared/runtime/play_report.h.

Each game's real runtime_override() is built with that game's switches, asked for every one of these functions, and its
answers are called. macOS on Apple silicon with clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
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

ANY, ARRAY, STRUCT = 'RKNS0_10Any64BitIdE', 'RKNS0_5ArrayE', 'RKNS0_6StructE'
#: What the three classes export in twelve libraries, SDK 4 to 21 (the constructors and destructors under both their names).
CLASSES = {
    'PlayReport': ['C1Ev', 'C2Ev', 'C1EPKc', 'C2EPKc', 'D1Ev', 'D2Ev', '5ClearEv', '9SetBufferEPvm', '10SetEventIdEPKc',
                   '14AddPlaceholderEPKca', '20SetOptInCheckEnabledEb', '7GetSizeEv', '8GetCountEv',
                   *(f'3AddEPKc{value}' for value in ('PKvm', ANY, ARRAY, STRUCT, 'S3_', 'b', 'd', 'f', 'l'))],
    'Array': ['C1Ev', 'C2Ev', '5ClearEv', '9SetBufferEPvm', '7GetSizeEv', '8GetCountEv', '9GetBufferEv',
              *(f'3AddE{value}' for value in ('PKc', ANY, STRUCT, 'b', 'd', 'f', 'l'))],
    'Struct': ['C1Ev', 'C2Ev', '5ClearEv', '9SetBufferEPvm', '7GetSizeEv', '8GetCountEv', '9GetBufferEv',
               *(f'3AddEPKc{value}' for value in (ANY, ARRAY, 'RKS1_', 'S3_', 'b', 'd', 'f', 'l'))],
}
BUILT_BY_THE_LIBRARY = [f'_ZN{"K" if "Get" in member else ""}2nn5prepo{len(name)}{name}{member}'
                        for name, members in CLASSES.items() for member in members]
SAVE, SAVE_FOR, SEND = (f'_ZN2nn5prepo10PlayReport{call}' for call in
                        ('4SaveEv', '4SaveERKNS_7account3UidE', '4SendERKNS_7account3UidE'))
SESSION_ID = '_ZN2nn5prepo12AddSessionIdEPNS0_10PlayReportEPKc'
#: What opens the console's service in the library, and AddInternetConnectionStatus, whose values the service fills in.
ASKS_THE_SERVICE = [SAVE, SAVE_FOR, SEND, SESSION_ID, '_ZN2nn5prepo10InitializeEv',
                    '_ZN2nn5prepo28RequestImmediateTransmissionEv',
                    '_ZN2nn5prepo27AddInternetConnectionStatusEPNS0_10PlayReportEPKcS4_S4_']
#: games/xcx/runtime/prepo_host.c is the service behind the library's own AddSessionId (games/xcx/tests/test_prepo_host.py).
HAS_THE_SERVICE = {'xcx': [SESSION_ID]}
TABLES = ('services.c', 'applet_host.c', 'offline_host.c', 'system_services.c')

# Prints "1 name" for a function the runtime answers and "0 name" for one the library runs, then what the answers do.
ASK = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
void *runtime_override(const char *);
static char report[64], cleared[8]; static unsigned clears;
static void library_clear(void *r) { clears += r == report; cleared[0] = 1; }   /* the game's own PlayReport::Clear() */
void *runtime_symbol(const char *name) { return strcmp(name, "_ZN2nn5prepo10PlayReport5ClearEv") ? 0 : (void *)library_clear; }
/* a C++ object is returned through x8 */
static void answer_in(uint64_t *place, void *f, void *r, void *uid) {
    register void *x0 __asm__("x0") = r; register void *x1 __asm__("x1") = uid;
    register uint64_t *x8 __asm__("x8") = place; register void *x16 __asm__("x16") = f;
    __asm__ volatile("blr x16" : "+r"(x0), "+r"(x1), "+r"(x8), "+r"(x16) :: "x2", "x3", "x4", "x5", "x6", "x7", "x9", "x10",
                     "x11", "x12", "x13", "x14", "x15", "x17", "x30", "cc", "memory");
}
int main(void) {
    static const char *const names[] = {NAMES};
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) printf("%d %s\n", runtime_override(names[i]) != 0, names[i]);
    unsigned (*save)(void *) = runtime_override(SAVE), (*save_for)(void *, void *) = runtime_override(SAVE_FOR);
    uint64_t uid[2] = {1, 2}, place[4]; memset(place, 0x55, sizeof place);
    if (save) { unsigned result = save(report); printf("save result %u clears %u\n", result, clears); }
    if (save_for) { unsigned result = save_for(report, uid); printf("save for a user result %u clears %u\n", result, clears); }
    void *send = runtime_override(SEND);
    if (send) { answer_in(place, send, report, uid);
        printf("send request %llx result %llx after it %d\n", (unsigned long long)place[0], (unsigned long long)place[1],
               place[2] == 0x5555555555555555 && place[3] == 0x5555555555555555); }
    return 0;
}
'''
ANSWERS = ['save result 0 clears 1', 'save for a user result 0 clears 2', 'send request 0 result 0 after it 1']


def games():
    """[(name, its folder, clang switches)] for every game with a runtime."""
    return runtimes() + [(name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *defines]) for name, defines in ALSO.items()]


def tables(runtime):
    """The files with this game's lookup, and any other that names a play report function in a table."""
    more = [f for f in sorted(runtime.glob('*.c')) if f.name not in TABLES and re.search(r'\{\s*"_ZNK?2nn5prepo', f.read_text())]
    return [runtime / name for name in TABLES if (runtime / name).exists()] + more


def with_lookup(game, program, also=(), arguments=()):
    """(exit code, output) of a program (its source, or a file of it) built with that game's own runtime_override() and run
    with these arguments; also: more files of the game's runtime. Exit code None: it does not build, the output says why."""
    _, folder, defines = game
    with tempfile.TemporaryDirectory() as out:
        out = Path(out)
        for header, text in GENERATED.items():
            (out / header).write_text(text)
        if not isinstance(program, Path):
            (out / 'program.c').write_text(program)
            program = out / 'program.c'
        switches = ['-std=gnu11', '-O0', '-w', *map(str, defines), *includes(folder), f'-I{out}']
        objects = []
        for source in [program, *tables(folder / 'runtime'), *also]:
            objects.append(out / f'{len(objects)}.o')
            made = clang(*switches, '-c', source, '-o', objects[-1])
            if made.returncode:
                return None, f'{source.name}: {made.stderr[-1500:]}'
        libraries, exe = [part for name in ('CoreFoundation', 'CoreGraphics', 'ImageIO') for part in ('-framework', name)], out / 'program'
        missing = set(MISSING.findall(clang(*objects, *libraries, '-o', exe).stderr))
        (out / 'rest.s').write_text(stand_ins(missing, objects))   # the other parts of the runtime: they answer nothing
        clang('-c', out / 'rest.s', '-o', out / 'rest.o')
        linked = clang(*objects, out / 'rest.o', *libraries, '-o', exe)
        if linked.returncode:
            return None, linked.stderr[-1500:]
        own = {name: str(out) for name in ('TOTK_PROFILE_DIR', 'PSV_PROFILE_DIR')}   # a game keeps its users there
        ran = subprocess.run([str(exe), *arguments], capture_output=True, text=True, timeout=60, cwd=out, env={**os.environ, **own})
    return ran.returncode, ran.stdout + (ran.stderr[-1500:] if ran.returncode else '')


def ask(game):
    """(name, {function: whether the runtime answers it}, what the answers did) from that game's own lookup."""
    names = ','.join(f'"{n}"' for n in [*BUILT_BY_THE_LIBRARY, *ASKS_THE_SERVICE])
    program = (ASK.replace('{NAMES}', '{' + names + '}').replace('SAVE_FOR)', f'"{SAVE_FOR}")')
               .replace('(SAVE)', f'("{SAVE}")').replace('(SEND)', f'("{SEND}")'))
    code, output = with_lookup(game, program)
    if code is None:
        return game[0], None, output
    lines = output.splitlines()
    answers = {line[2:]: line[0] == '1' for line in lines if line[:2] in ('0 ', '1 ')}
    did = [line for line in lines if line[:2] not in ('0 ', '1 ')]
    return game[0], answers, did if code == 0 else [*did, f'exit {code}']


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'the runtimes are for Apple silicon')
class PlayReports(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            cls.asked = list(pool.map(ask, games()))

    def test_every_lookup_is_built(self):
        self.assertGreater(len(self.asked), 35)
        for name, answers, did in self.asked:
            with self.subTest(game=name):
                self.assertIsNotNone(answers, did)
                self.assertEqual(len(answers), len(BUILT_BY_THE_LIBRARY) + len(ASKS_THE_SERVICE))

    def test_the_library_builds_the_whole_report(self):
        for name, answers, _ in self.asked:
            with self.subTest(game=name):
                replaced = [n for n in BUILT_BY_THE_LIBRARY if answers and answers[n]]
                self.assertEqual(replaced, [], f'the runtime answers {len(replaced)} of the {len(BUILT_BY_THE_LIBRARY)} '
                                 'functions that build a report; the others then use a buffer nobody set')

    def test_nothing_asks_the_console_service(self):
        for name, answers, _ in self.asked:
            with self.subTest(game=name):
                asked = [n for n in ASKS_THE_SERVICE if answers and not answers[n]]
                self.assertEqual(asked, HAS_THE_SERVICE.get(name, []),
                                 'here the library opens the prepo service, which only xcx has, for its session id')

    def test_a_saved_report_is_empty_again_and_a_sent_one_is_done(self):
        """As the library leaves them: Save ends with the report cleared, Send returns {no request, result 0} (its
        GetCompletionEvent then gives an event that is already signalled)."""
        for name, _, did in self.asked:
            with self.subTest(game=name):
                self.assertEqual(did, ANSWERS)


if __name__ == '__main__':
    unittest.main()
