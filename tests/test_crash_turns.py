"""One crash report at a time (shared/runtime/crash_log.h, 2026-12-22). Threads that read the same bad data crash within a
millisecond of each other, and the first to finish ended the process: reports 190 and 789 on the site end in the middle of
one thread's report with another's lines across it, and others stop in the middle of the game's output. The same happens
when the window closes at that moment.

A real program with the handlers' shape crashes on one thread; in the middle of that report another thread crashes, aborts,
fails, gets a SIGTERM, closes the window or returns from main. The first report must be whole, the other thread's must
follow it whole under its own heading, and nothing may wait for ever.

The game's output in it must be whole too. One thread takes it out of a pipe into a ring (the log is off for players), and a
crash used to copy the ring and the pipe while that thread had the last lines in its hands: they were in neither. This file
found it, failing once on a busy Mac (2026-12-22); SLOW makes that moment 20 ms long."""
import re
import subprocess
import sys
import tempfile
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/builder_jobs'))
import error_reports as er

ANOTHER = "--- another thread's crash ---\n"
PROGRAM = r'''
#include "crash_log.h"
#include <signal.h>
#include <stdatomic.h>
static _Atomic int middle, stuck, nested;
static const char *mode;
static void say(const char *s) { write(2, s, strlen(s)); }
static const char *me(void) { static __thread char name[32]; pthread_getname_np(pthread_self(), name, sizeof name); return name; }
static void handler(int num, siginfo_t *info, void *context) {
  (void)info;
  const char *who = me();
  crash_log_begin("signal");
  say("[totk] signal=0x000000000000000b\npc="); crash_put_hex(2, ((ucontext_t *)context)->uc_mcontext->__ss.__pc);
  say("\nmain offset=0x00000000000000"); say(who[0] == 'F' ? "a1" : "b2");
  say("\nstart of "); say(who); say("\n");
  if (who[0] == 'F') {
    atomic_store(&middle, 1);
    if (stuck) for (;;) sleep(1);
    if (nested && num == SIGSEGV) *(volatile int *)mmap(NULL, 16384, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0) = 1;
    usleep(400000);   /* the others crash, close, end in here */
  }
  say("frame lr=0x0000000000000002\nend of "); say(who); say("\n");
  crash_put_memory(context);
  mng_exit_signal(128 + num, "exit-crash", "a crash: the report above");
}
static void abort_report(int num) {   /* the loaders' own */
  (void)num; crash_log_begin("abort"); say("[totk] host abort, call stack:\n"); say("end of "); say(me()); say("\n");
  crash_log_end(); signal(SIGABRT, SIG_DFL); raise(SIGABRT);
}
static void die(uint64_t mark) {
  uint64_t *object = calloc(1, 4096); object[2] = mark; object[3] = 8;
  register uint64_t *x19 __asm__("x19") = object;
  __asm__ volatile("ldr x21, [%0, #24]\n ldr x22, [x21]\n" :: "r"(x19) : "x21", "x22", "memory");
}
static void *first(void *a) { (void)a; pthread_setname_np("First"); die(0xf1f1f1f1f1f1ull); return NULL; }
static void *other(void *a) {
  char name[16]; snprintf(name, sizeof name, "Other%d", (int)(intptr_t)a); pthread_setname_np(name);
  while (!atomic_load(&middle)) usleep(1000);
  if (!strcmp(mode, "abort")) abort();
  if (!strcmp(mode, "named-abort")) mng_abort("exit-die", "the graphics layer gave up");
  if (!strcmp(mode, "fail")) mng_fail(1, "exit-fail", "a table did not fit");
  if (!strcmp(mode, "close")) mng__exit(0, "exit-close", "the window's close button");
  if (!strcmp(mode, "exit")) exit(0);
  if (!strcmp(mode, "term")) kill(getpid(), SIGTERM);
  if (!strcmp(mode, "crash") || !strcmp(mode, "stuck") || !strcmp(mode, "many")) die(0xe1e1e1e1e100ull + (uint64_t)(intptr_t)a);   /* bytes that read as no text: a report masks text */
  return NULL;
}
#include <sys/mman.h>
int main(int argc, char **argv) {
  (void)argc; mode = argv[1];
  int f = open(argv[2], O_WRONLY | O_CREAT | O_APPEND, 0644); dup2(f, 1); dup2(f, 2); close(f);
  crash_log_start();
  struct sigaction a; memset(&a, 0, sizeof a); a.sa_sigaction = handler; a.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &a, NULL); sigaction(SIGBUS, &a, NULL);
  struct sigaction b; memset(&b, 0, sizeof b); b.sa_handler = abort_report; sigaction(SIGABRT, &b, NULL);
  stuck = !strcmp(mode, "stuck"); nested = !strcmp(mode, "nested");
  uint64_t printed = 0;
  for (int i = 0; i < LINES; i++) {
    printed += (uint64_t)fprintf(stderr, "line %d of the game's output\n", i);
    /* a full pipe drops lines, which is meant: a game thread never waits. Not what this file is about */
    while (i % 256 == 255 && crash_pipe >= 0 && __atomic_load_n(&crash_ring_head, __ATOMIC_ACQUIRE) < printed) usleep(1000);
  }
  pthread_t t[8]; pthread_create(&t[0], NULL, first, NULL);
  int others = !strcmp(mode, "many") ? 5 : 1;
  for (int i = 0; i < others; i++) pthread_create(&t[i + 1], NULL, other, (void *)(intptr_t)(i + 1));
  while (!atomic_load(&middle)) usleep(1000);
  if (!strcmp(mode, "return")) return 0;
  for (;;) sleep(1);
}
'''.replace('#include <signal.h>\n', '#include <signal.h>\n#include <sys/mman.h>\n', 1).replace('#include <sys/mman.h>\nint main', 'int main', 1)

#: the reader is held up between taking a block out of the pipe and putting it in the ring
SLOW = r'''
#include <unistd.h>
static ssize_t slow_read(int fd, void *to, size_t n) { ssize_t r = read(fd, to, n); if (r > 0 && n == 65536) usleep(20000); return r; }
#define read slow_read
'''

#: how the other thread (or main) ends the game in the middle of the first one's report
MODES = ('crash', 'many', 'abort', 'named-abort', 'fail', 'close', 'exit', 'return', 'term', 'nested', 'stuck')
SLOW_MODES = ('crash', 'return', 'term', 'only')
#: the longest wait in the run whose first report never ends. Every other run has the games' own 10 s: with 1.5 s in all of
#: them a first report slower than that, on a busy Mac, failed this file (2026-12-23)
TURN_MS = 1500


@unittest.skipUnless(sys.platform == 'darwin', 'the crash log is for macOS')
class CrashTurns(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.tmp = Path(tmp.name)
        def build(name, text, lines, *defines):
            source = cls.tmp / f'{name}.c'
            source.write_text(text)
            subprocess.run(['xcrun', 'clang', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', f'-DLINES={lines}', *defines,
                            f'-I{ROOT / "shared/runtime"}', str(source), '-o', str(cls.tmp / name)], check=True)
        build('Crasher', PROGRAM, 2000)
        build('Stuck', PROGRAM, 2000, f'-DCRASH_TURN_MS={TURN_MS}')
        build('Slow', SLOW + PROGRAM, 200)   # the program does not wait for the reader before it crashes
        jobs = [(mode, log) for mode in MODES for log in (False, True)]
        with ThreadPoolExecutor(6) as pool:
            slow = [pool.submit(cls.run_one, mode, False, 'Slow') for mode in SLOW_MODES]
            cls.runs = dict(zip(jobs, pool.map(lambda job: cls.run_one(*job, 'Stuck' if job[0] == 'stuck' else 'Crasher'), jobs)))
            cls.slow = dict(zip(SLOW_MODES, (run.result() for run in slow)))

    @classmethod
    def run_one(cls, mode, log, program='Crasher'):
        """(the exit status, the crash file's text, seconds) of one run; log: stderr is a file, as with TOTK_DEBUG_LOG."""
        home = Path(tempfile.mkdtemp(dir=cls.tmp))
        start = time.monotonic()
        done = subprocess.run([str(cls.tmp / program), mode, str(home / 'game.log') if log else '/dev/null'],
                              env={'HOME': str(home), 'PATH': '/usr/bin:/bin'}, timeout=60)
        files = list((home / 'Library/Logs/MacNativeGames/crashes').iterdir())
        return done.returncode, files[0].read_text() if len(files) == 1 else f'{len(files)} crash files', time.monotonic() - start

    def each(self, check, *modes):
        """check(mode, the exit status, the crash file's text, seconds) of each mode, with the log off and on."""
        for mode in modes:
            for log in (False, True):
                with self.subTest(mode=mode, log=log):
                    check(mode, *self.runs[mode, log])

    def whole(self, report, who, mark):
        """One thread's report from its first line to the reason line, its own memory in it and nobody else's lines."""
        at = [report.find(s) for s in (f'start of {who}\n', f'end of {who}\n', '--- memory ---\n', '--- end of memory ---\n', '[exit] exit-crash (code 139)')]
        self.assertNotIn(-1, at, report[-1500:])
        self.assertEqual(at, sorted(at))
        for name in {'First', 'Other1', 'Other2'} - {who}:
            self.assertNotIn(f'of {name}\n', report)
        self.assertIn(f'{mark:#x}', report[at[2]:at[3]])

    def test_the_last_lines_before_the_crash_are_there(self):
        for mode, (status, text, seconds) in self.slow.items():
            with self.subTest(mode=mode):
                output = er.parse_crash(text)[1]
                self.assertEqual([line for line in output.splitlines() if line.startswith('line ')], [f"line {i} of the game's output" for i in range(200)])

    def test_the_first_report_is_whole_however_another_thread_ends_the_game(self):
        def check(mode, status, text, seconds):
            _, output, report = er.parse_crash(text)
            self.assertIn("line 1999 of the game's output\n", output)
            self.whole(report.partition(ANOTHER)[0], 'First', 0xf1f1f1f1f1f1)
        self.each(check, 'crash', 'many', 'abort', 'named-abort', 'fail', 'close', 'exit', 'return', 'term')

    def test_another_crash_follows_under_its_own_heading(self):
        def check(mode, status, text, seconds):
            parts = er.parse_crash(text)[2].split(ANOTHER)
            self.assertEqual(len(parts), 2)
            self.assertRegex(parts[1], r'\Athread: Other1 \(id \d+\)\n')
            self.whole(parts[1], 'Other1', 0xe1e1e1e1e101)
            self.assertEqual(status, 139)
        self.each(check, 'crash')

    def test_an_abort_and_a_fatal_end_follow_too(self):
        last = {'abort': 'host abort, call stack:\nend of Other1\n', 'fail': '[exit] exit-fail (code 1): a table did not fit',
                'named-abort': '[exit] exit-die (code 134): the graphics layer gave up'}

        def check(mode, status, text, seconds):
            parts = er.parse_crash(text)[2].split(ANOTHER)
            self.assertEqual(len(parts), 2)   # one heading, though an mng_abort comes to abort_report as well
            self.assertIn(last[mode], parts[1])
            self.assertEqual('end of Other1' in parts[1], mode != 'fail')
        self.each(check, *last)

    def test_every_thread_of_several(self):
        def check(mode, status, text, seconds):
            parts = er.parse_crash(text)[2].split(ANOTHER)
            self.assertEqual(sorted(re.search(r'end of (\w+)', p).group(1) for p in parts), ['First'] + [f'Other{i}' for i in range(1, 6)])
            self.assertLess(seconds, 20)
        self.each(check, 'many')

    def test_an_end_that_was_asked_for_leaves_the_crash_as_the_reason(self):
        def check(mode, status, text, seconds):
            report = er.parse_crash(text)[2]
            self.assertNotIn(ANOTHER, report)
            self.assertNotIn('exit-close', report)
            self.assertEqual(status, 139)
        self.each(check, 'close', 'exit', 'return')

    def test_a_crash_in_the_handler_itself_ends_the_game(self):
        def check(mode, status, text, seconds):
            self.assertIn('start of First\n', text)
            self.assertNotIn(ANOTHER, text)
            self.assertNotEqual(status, 0)
            self.assertLess(seconds, 20)
        self.each(check, 'nested')

    def test_a_stuck_handler_holds_nobody_for_ever(self):
        def check(mode, status, text, seconds):
            self.assertIn('end of Other1\n', text)
            self.assertEqual(status, 139)
            self.assertGreater(seconds, TURN_MS / 1000)
            self.assertLess(seconds, 2 * TURN_MS / 1000)   # one wait for the whole end, not one at each step of it
        self.each(check, 'stuck')

    def test_the_header_says_where_the_apps_own_code_is(self):
        def check(mode, status, text, seconds):
            fields, _, report = er.parse_crash(text)
            self.assertRegex(er.app_location(report, fields), r'\ACrasher\+0x[0-9a-f]{3,5}\Z')
        self.each(check, 'crash')

    def test_the_message_is_the_first_threads(self):
        def check(mode, status, text, seconds):
            self.assertEqual(er.crash_message('signal', er.parse_crash(text)[2]), 'signal 11 at main offset=0x00000000000000a1')
        self.each(check, 'crash', 'many', 'abort', 'fail')


if __name__ == '__main__':
    unittest.main()
