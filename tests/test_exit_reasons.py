"""Every way out of a game's process says why (user 2026-12-13: "代码里不允许 无声退出，退出都要有原因"; "代码里保证 不要有
无声退出"). A player's Tears of the Kingdom NS2 ended a minute or two after each of five starts with no word anywhere: the
game's log is off for players, so runtime_fail's line, die()'s, the memory watchdog's and the window's close were lost,
and macOS only noted a "voluntary" exit. Our own long run at 4K ended by a window close that nobody owned.

shared/runtime/exit_reason.h is the one way out (mng_exit, mng__exit, mng_fail, mng__fail, mng_abort, mng_exit_signal,
mng_quit, mng_window_closed): the line "[exit] <why> (code N): <reason>" on stderr and in
~/Library/Logs/MacNativeGames/exits.log, and for an end nobody asked for the crash log (crash_log.h) with that line as the
output's last line, which tools/builder_jobs/error_reports.py sends to the site as the report's message.

This test refuses a plain exit(), _exit(), _Exit(), quick_exit(), abort(), terminate:, kill(getpid(), ...) or
raise(SIGTERM ...) in any game's code (its runtime, its app's launcher, its iPhone app, the graphics layer, VR); checks the
whys, that every close request names who asked, that every window's close and run loop say why the app ended, and that
every game finds the header; and builds real programs with crash_log.h to check the line, the ledger, the crash file and
a signal's sender."""
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADER = 'shared/runtime/exit_reason.h'
SOURCE = ('.c', '.m', '.h', '.inc', '.mm', '.cpp', '.cc', '.hpp')
RAW_EXIT = re.compile(r'(?<![A-Za-z0-9_.>$])(_exit|_Exit|exit|quick_exit|abort)\s*\(|\bterminate\s*:'
                      r'|\bkill\s*\(\s*getpid\s*\(|\braise\s*\(\s*SIG(TERM|KILL|INT|HUP|QUIT)\b')
WHY = re.compile(r'^exit-[A-Za-z0-9._-]+$')
WHY_CALLS = re.compile(r'\b(?:mng_exit|mng__exit|mng_fail|mng__fail|mng_exit_signal)\s*\([^,;]+,\s*"([^"]*)"'
                       r'|\b(?:mng_abort|mng_quit)\s*\(\s*"([^"]*)"')


def game_code(path):
    """The code that runs in a game's process or its app's launcher: the shared runtime, app and graphics layer, each
    game's runtime / app / ios / graphics layer, and VR; not its tests and probes."""
    p = path.split('/')
    if re.search(r'(^|/)(tests?|probes?)/', path, re.I):
        return False
    return ((p[0] == 'shared' and len(p) > 2 and p[1] in ('runtime', 'app'))
            or p[:3] == ['shared', 'third_party', 'd2r_gfx']
            or (p[0] == 'games' and len(p) > 3 and p[2] in ('runtime', 'app', 'ios'))
            or (p[0] == 'games' and len(p) > 4 and p[2:4] == ['third_party', 'd2r_gfx'])
            or (p[0] == 'zeldaVR' and len(p) > 2 and p[1] in ('gfx', 'runtime')))


def game_files():
    """Each file once: links into shared/ are read where they point."""
    listed = subprocess.run(['git', '-C', str(ROOT), 'ls-files'], capture_output=True, text=True, check=True).stdout
    return [f for f in listed.splitlines() if f.endswith(SOURCE) and game_code(f) and not (ROOT / f).is_symlink()]


def code_only(text):
    """The text with comments and string / character literals emptied, lines kept."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('//', i):
            j = text.find('\n', i)
            i = n if j < 0 else j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append('\n' * text.count('\n', i, j))
            i = j
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c and not (c == "'" and text[j] == '\n'):
                j += 2 if text[j] == '\\' else 1
            out.append(c + c + '\n' * text.count('\n', i, min(j + 1, n)))
            i = j + 1
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def raw_exits(text):
    """(line, what) of every way out that does not go through exit_reason.h."""
    code = code_only(text)
    return [(code.count('\n', 0, m.start()) + 1, m.group(0)) for m in RAW_EXIT.finditer(code)]


def read(path):
    return (ROOT / path).read_text(encoding='utf-8', errors='replace')


def line_of(code, at):
    return code.count('\n', 0, at) + 1


class NoSilentExit(unittest.TestCase):
    def test_the_scan_finds_a_plain_exit(self):
        """The scan sees what it is there to refuse, and not what only looks like it."""
        planted = ('void f(int x) {\n  if (x) exit(1);\n  _exit(2);\n  abort ();\n  [NSApp terminate:nil];\n'
                   '  kill(getpid(), SIGTERM);\n  raise(SIGTERM);\n}\n')
        self.assertEqual([line for line, _ in raw_exits(planted)], [2, 3, 4, 5, 6, 7])
        allowed = ('/* exit(1) in a comment */\n// abort();\nputs("exit(1)");\nmng_exit(0, "exit-x", "y");\n'
                   'mng__fail(1, "exit-x", "y");\nmng_abort("exit-x", "y");\natexit(f);\npthread_exit(NULL);\n'
                   'self.exit(1);\np->exit(1);\n[task terminate];\n')
        self.assertEqual(raw_exits(allowed), [])

    def test_no_game_code_ends_without_a_reason(self):
        files = game_files()
        self.assertGreater(len(files), 300, 'the scan found too few files: the paths moved?')
        found = [f'{f}:{line}: {what}' for f in files if f != HEADER for line, what in raw_exits(read(f))]
        self.assertEqual(found, [], 'a way out with no reason line: use mng_exit / mng__exit (asked for), mng_fail / '
                         'mng__fail / mng_abort (nobody asked), mng_exit_signal (a signal handler), mng_quit (AppKit) from '
                         'shared/runtime/exit_reason.h')

    def test_each_why_is_a_short_exit_name(self):
        """error_reports.py sends why[:20] as the report's kind and reads an "exit…" why as a fatal exit."""
        bad, seen = [], 0
        for f in game_files() + [HEADER]:
            for m in WHY_CALLS.finditer(read(f)):
                why = next(g for g in m.groups() if g is not None)
                seen += 1
                if not WHY.match(why) or len(why) > 20:
                    bad.append(f'{f}: {why!r}')
        self.assertEqual(bad, [])
        self.assertGreater(seen, 100)
        signals = re.findall(r'\{SIG\w+, "SIG\w+", "([^"]*)"', read(HEADER))   # mng_exit_signal_table
        self.assertGreater(len(signals), 10)
        for why in signals:
            self.assertTrue(WHY.match(why) and len(why) <= 20, why)

    def test_every_close_request_names_who_asked(self):
        """The window's close says who closed it: each runtime_front_request_close() call has mng_close_because() right
        before it (the 4K run's close had nobody's name)."""
        missing, calls = [], 0
        for f in game_files():
            code = code_only(read(f))
            for m in re.finditer(r'\bruntime_front_request_close\s*\(\s*\)\s*;', code):
                if re.search(r'\bvoid\s+$', code[max(0, m.start() - 20):m.start()]):
                    continue   # its declaration
                calls += 1
                if not re.search(r'\bmng_close_because\s*\([^;]*\)\s*;\s*$', code[:m.start()]):
                    missing.append(f'{f}:{line_of(code, m.start())}')
        self.assertEqual(missing, [])
        self.assertGreater(calls, 20)

    def test_every_menus_quit_is_the_one_that_names_itself(self):
        """mng_menu_quit_watch knows a menu's Quit by its action, performClose:."""
        items, wrong = 0, []
        for f in game_files():
            for number, line in enumerate(read(f).splitlines(), 1):
                if re.search(r'"(?:退出|Quit) ?["\w]', line) and '@selector(' in line and '@"q"' in line:
                    items += 1
                    if '@selector(performClose:)' not in line:
                        wrong.append(f'{f}:{number}')
        self.assertEqual(wrong, [])
        self.assertGreater(items, 20)

    def test_every_window_close_and_run_loop_says_why_the_app_ended(self):
        closes, loops, seen = [], [], 0
        for f in game_files():
            code = code_only(read(f))
            for m in re.finditer(r'-\s*\(void\)\s*windowWillClose\s*:\s*\(NSNotification \*\)\s*\w+\s*\{', code):
                seen += 1
                head = code[m.end():m.end() + 400]
                ends = code[m.end():m.end() + 9000]
                named = 'mng_window_close_reason(' in head
                if not (named and ('mng_window_closed(' in ends or 'mng_close_because(' in head)) and 'mng_quit(' not in head:
                    closes.append(f'{f}:{line_of(code, m.start())}')
            for m in re.finditer(r'\[\s*NSApp\s+run\s*\]', code):
                if not re.search(r'\b(mng_game_window_runs|mng_quit_watch)\s*\(\s*\)\s*;\s*$', code[:m.start()]):
                    loops.append(f'{f}:{line_of(code, m.start())}')
        self.assertEqual(closes, [], 'windowWillClose: says why the window closed (mng_window_close_reason) and ends through '
                         'mng_window_closed (or names it, mng_close_because, for an app that ends with its window), or ends '
                         'through mng_quit')
        self.assertEqual(loops, [], '[NSApp run] follows mng_game_window_runs() (a game) or mng_quit_watch() (a launcher)')
        self.assertGreater(seen, 25)

    def test_each_launcher_names_its_own_game(self):
        """The player reads which game could not start: Pokemon Legends: Arceus said "Bayonetta 3 could not start", copied
        with that game's launcher."""
        seen = {}
        for path in sorted(ROOT.glob('games/*/app/launcher.m')):
            text = path.read_text(encoding='utf-8', errors='replace')
            title = re.search(r'\.window\.title = @"([^"]+)"', text)
            if title:
                seen[path.parts[-3]] = (title[1], set(re.findall(r'"([^"]+?) (?:could not start|no pudo arrancar)"', text)))
        self.assertEqual({game: said for game, (title, said) in seen.items() if said != {title}}, {})
        self.assertGreater(len(seen), 5)

    def test_every_game_finds_the_header(self):
        """As crash_log.h: a link in each game's runtime/ and graphics host/ (their includes look there)."""
        target = (ROOT / HEADER).resolve()
        missing = []
        for runtime in sorted((ROOT / 'games').glob('*/runtime')):
            if (runtime / 'crash_log.h').exists() and (runtime / 'exit_reason.h').resolve() != target:
                missing.append(str((runtime / 'exit_reason.h').relative_to(ROOT)))
        for host in [ROOT / 'shared/third_party/d2r_gfx/host', *sorted((ROOT / 'games').glob('*/third_party/d2r_gfx/host'))]:
            if (host / 'dm.h').exists() and (host / 'exit_reason.h').resolve() != target:
                missing.append(str((host / 'exit_reason.h').relative_to(ROOT)))
        if (ROOT / 'zeldaVR/runtime/exit_reason.h').resolve() != target:
            missing.append('zeldaVR/runtime/exit_reason.h')
        self.assertEqual(missing, [])
        crash = read('shared/runtime/crash_log.h')
        for call in ('#include "exit_reason.h"', '__atomic_store_n(&mng_exit_hook, crash_log_begin', 'mng_exit_signals();',
                     'mng_exit_watch();'):
            self.assertIn(call, crash)
        self.assertIn('#include "exit_reason.h"', read('shared/third_party/d2r_gfx/host/dm.h'))


PROGRAM = r'''
#include "crash_log.h"
/* A library's handler in front of crash_log_start's, as .NET NativeAOT's for SIGUSR1: it takes each signal, then passes
   it on to the handler it replaced */
static struct sigaction library_replaced;
static volatile sig_atomic_t library_took;
static void library_handler(int sig, siginfo_t *info, void *context) {
    library_took++;
    if (library_replaced.sa_flags & SA_SIGINFO) library_replaced.sa_sigaction(sig, info, context);
    else if (library_replaced.sa_handler != SIG_IGN && library_replaced.sa_handler != SIG_DFL) library_replaced.sa_handler(sig);
}
/* start_notice.h's place: what reaches the player's screen, and whether the ledger had the reason by then */
static void told(const char *reason) {
    char ledger[1024], path[1024];
    snprintf(ledger, sizeof ledger, "%s/Library/Logs/MacNativeGames/exits.log", getenv("HOME"));
    snprintf(path, sizeof path, "%s/told.txt", getenv("HOME"));
    struct stat st;
    int written = !stat(ledger, &st) && st.st_size > 0;
    FILE *f = fopen(path, "a");
    if (f) { fprintf(f, "%s: %s\n", written ? "after the ledger" : "before the ledger", reason); fclose(f); }
}
int main(int argc, char **argv) {
    (void)argc;
    const char *what = argv[1];
    if (!strncmp(what, "told-", 5)) { mng_exit_notice_hook = told; what += 5; }
    /* The signals at their default, as a game the Launcher starts gets them: a test runner started in the background of
       a shell passes SIGINT and SIGQUIT on ignored, crash_log_start keeps an ignore it inherits (mng_exit_signals), and
       the test's SIGINT then ended nothing (2026-12-14: a 30 s timeout in a background run, none in the foreground) */
    if (!strcmp(what, "signal") || !strcmp(what, "game-signal")) { signal(SIGINT, SIG_DFL); signal(SIGQUIT, SIG_DFL); }
    crash_log_start();
    puts("[test] the game's output before its end");
    if (!strcmp(what, "chained")) {
        mng_exit_in_game = 1;
        struct sigaction a;
        memset(&a, 0, sizeof a);
        a.sa_sigaction = library_handler;
        a.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&a.sa_mask);
        sigaction(SIGUSR1, &a, &library_replaced);
        for (int i = 0; i < 5; i++) raise(SIGUSR1);
        mng_exit(0, "exit-test-chained", "the library took %d signals", (int)library_took);
    }
    if (!strcmp(what, "pipe")) {   /* a pipe whose reader is gone, twice; then what a child program gets */
        mng_exit_in_game = 1;
        int p[2];
        if (pipe(p)) return 8;
        close(p[0]);
        int failed = 0;
        for (int i = 0; i < 2; i++) failed += write(p[1], "x", 1) == -1 && errno == EPIPE;
        int child = system("kill -PIPE $$; exit 3");
        mng_exit(0, "exit-test-pipe", "%d writes failed with EPIPE, a child ended by signal %d", failed, WIFSIGNALED(child) ? WTERMSIG(child) : 0);
    }
    if (!strcmp(what, "fail")) mng_fail(7, "exit-test-fail", "the reason %d", 42);
    if (!strcmp(what, "asked")) mng_exit(0, "exit-test-asked", "a test's own end");
    if (!strcmp(what, "unnamed")) { mng_exit_in_game = 1; exit(5); }
    if (!strcmp(what, "tool")) return 0;
    if (!strcmp(what, "game-signal")) mng_exit_in_game = 1;   /* as mng_game_window_runs() before the game's window */
    if (!strcmp(what, "signal") || !strcmp(what, "game-signal")) { puts("[test] waiting"); for (;;) pause(); }
    return 9;
}
'''


class ProgramRun:
    """A built program (cls.dir, cls.exe) run with its own home folder: its ledger and its crash files."""

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir, ignore_errors=True)

    def setUp(self):
        self.home = Path(tempfile.mkdtemp(prefix='home-', dir=self.dir))
        self.logs = self.home / 'Library/Logs/MacNativeGames'

    def start(self, what):
        return subprocess.Popen([str(self.exe), what], env={'HOME': str(self.home), 'PATH': '/usr/bin:/bin'},
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def run_to_end(self, what):
        self.status = self.start(what).wait(timeout=30)
        return self.status

    def ledger(self):
        return (self.logs / 'exits.log').read_text().splitlines()

    def crash_files(self):
        return sorted((self.logs / 'crashes').glob('*.txt'))

    def crash(self):
        from tools.builder_jobs import error_reports
        files = self.crash_files()
        ledger = self.logs / 'exits.log'
        self.assertEqual(len(files), 1, f'{files}; the program ended with {getattr(self, "status", None)}, its ledger: '
                                        f'{ledger.read_text() if ledger.is_file() else "none"}')
        return error_reports.parse_crash(files[0].read_text())


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'builds a Mac program')
class RealProgram(ProgramRun, unittest.TestCase):
    """A program built with crash_log.h (the loaders' way), its stderr on /dev/null as the players' launcher leaves it."""

    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp(prefix='exit-reasons-'))
        (cls.dir / 'main.c').write_text(PROGRAM)
        cls.exe = cls.dir / 'game'
        subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "shared/runtime"}',
                        str(cls.dir / 'main.c'), '-o', str(cls.exe)], check=True)

    def test_the_header_builds_where_only_part_of_appkit_is(self):
        """GameController defines APPKIT_EXTERN without the window classes: a file with it and the header (an input probe
        that builds gamepad.m and input.c as one, games/odyssey/tests/test_input.py) still builds."""
        source = self.dir / 'partial.m'
        source.write_text('#import <GameController/GameController.h>\n#include "exit_reason.h"\n'
                          'int main(void) { mng_game_window_runs(); mng_quit("exit-test", "%d", 1); }\n')
        build = subprocess.run(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-fsyntax-only',
                                f'-I{ROOT / "shared/runtime"}', str(source)], capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, build.stderr)

    def test_an_end_nobody_asked_for_leaves_its_line_and_crash_log(self):
        self.assertEqual(self.run_to_end('fail'), 7)
        line = '[exit] exit-test-fail (code 7): the reason 42'
        self.assertEqual(len(self.ledger()), 1)
        self.assertRegex(self.ledger()[0], r'^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ game\[\d+\] ' + re.escape(line) + '$')
        fields, output, _ = self.crash()
        self.assertEqual(fields['why'], 'exit-test-fail')
        lines = [x for x in output.splitlines() if x.strip()]
        self.assertEqual(lines[-1], line, "the reason is the output's last line: the site's message")
        self.assertIn("[test] the game's output before its end", output)

    def test_the_players_notice_comes_after_the_reason_is_on_the_disk(self):
        """mng_exit_notice_hook (start_notice.h): an end nobody asked for only, never in a signal handler."""
        notice = self.home / 'told.txt'
        self.assertEqual(self.run_to_end('told-fail'), 7)
        self.assertEqual(notice.read_text(), 'after the ledger: the reason 42\n')
        notice.unlink()
        self.assertEqual(self.run_to_end('told-asked'), 0)
        self.assertFalse(notice.exists(), 'an end somebody asked for tells nobody')
        (self.logs / 'exits.log').unlink()
        status, _ = self.signalled('told-game-signal', signal.SIGTERM)
        self.assertEqual(status, -signal.SIGTERM)
        self.assertFalse(notice.exists(), 'a signal handler may not talk to the window server')

    def test_an_asked_end_leaves_its_line_only(self):
        self.assertEqual(self.run_to_end('asked'), 0)
        self.assertEqual([x.split('] ', 1)[1] for x in self.ledger()], ["[exit] exit-test-asked (code 0): a test's own end"])
        self.assertEqual(self.crash_files(), [])

    def test_an_exit_with_no_reason_in_the_game_is_caught(self):
        self.assertEqual(self.run_to_end('unnamed'), 5)
        self.assertEqual(len(self.ledger()), 1)
        self.assertRegex(self.ledger()[0], r'\[exit\] exit-unnamed: main returned or exit\(\) was called with no reason line; '
                                           r'the callers: .*\bexit main start$')
        fields, _, _ = self.crash()
        self.assertEqual(fields['why'], 'exit-unnamed')

    def test_a_tool_that_returns_leaves_a_line_and_no_crash_log(self):
        self.assertEqual(self.run_to_end('tool'), 0)
        self.assertEqual(len(self.ledger()), 1)
        self.assertIn('exit-unnamed', self.ledger()[0])
        self.assertEqual(self.crash_files(), [])

    def signalled(self, what, sig, send=None):
        """The program waiting, then the signal from this test: its exit status and its ledger line."""
        game = self.start(what)
        deadline = time.time() + 20
        while time.time() < deadline and not (self.logs / 'crashes').is_dir():
            time.sleep(0.05)
        time.sleep(0.3)   # past crash_log_start: the handlers are in
        send(game) if send else game.send_signal(sig)
        status = game.wait(timeout=30)
        self.assertEqual(len(self.ledger()), 1)
        return status, self.ledger()[0]

    def test_a_signal_names_its_sender_and_keeps_the_exit_status(self):
        status, entry = self.signalled('game-signal', signal.SIGTERM)
        self.assertEqual(status, -signal.SIGTERM, 'the same end as before: by SIGTERM')
        self.assertIn('[exit] exit-sigterm (code 143): SIGTERM (15): asked to end', entry)
        self.assertIn(f'sent by pid {os.getpid()}', entry)
        fields, output, _ = self.crash()
        self.assertEqual(fields['why'], 'exit-sigterm')
        self.assertTrue([x for x in output.splitlines() if x.strip()][-1].startswith('[exit] exit-sigterm (code 143)'))

    def test_the_end_of_the_session_is_no_crash(self):
        """Logging out, restarting or shutting down with a game open: loginwindow sends it SIGTERM. The line says so, and
        no crash log goes to the site."""
        sender = self.home / 'loginwindow'
        subprocess.run(['xcrun', 'clang', '-x', 'c', '-', '-o', sender], check=True, text=True,
                       input='#include <signal.h>\n#include <stdlib.h>\n#include <unistd.h>\n'
                             'int main(int c, char **v) { int e = kill(atoi(v[1]), SIGTERM); sleep(1); return e; }\n')
        status, entry = self.signalled('game-signal', signal.SIGTERM,
                                       send=lambda game: subprocess.Popen([sender, str(game.pid)]).wait())
        self.assertEqual(status, -signal.SIGTERM)
        self.assertIn('(loginwindow): the Mac logs out, restarts or shuts down', entry)
        self.assertEqual(self.crash_files(), [])

    def test_a_request_to_end_a_tool_is_a_cancel(self):
        """Packaging runs the game's program as a tool (pipeline-archive, seed-shaders); stopping the build sends the
        group SIGINT (tools/builder_jobs/build_job.py): the line says so, and no crash log goes to the site."""
        status, entry = self.signalled('signal', signal.SIGINT)
        self.assertEqual(status, -signal.SIGINT)
        self.assertIn('[exit] exit-sigint (code 130): SIGINT (2): interrupted', entry)
        self.assertEqual(self.crash_files(), [])

    def test_a_signal_nobody_takes_fails_a_tool_too(self):
        status, entry = self.signalled('signal', signal.SIGUSR1)
        self.assertEqual(status, -signal.SIGUSR1)
        self.assertIn('[exit] exit-sigusr1 (code 158): SIGUSR1 (30): a user signal 1 nobody takes', entry)
        fields, _, _ = self.crash()
        self.assertEqual(fields['why'], 'exit-sigusr1')

    def test_a_signal_another_handler_took_and_passed_on_ends_nothing(self):
        """A library that puts its handler in front of the reason handler and passes each signal it takes on to the
        handler it replaced: .NET NativeAOT does so with SIGUSR1 at every GC, and OoT loads such a library (its
        write-proof analyzer) during the opening movie. 2026-12-13 the reason handler ended the game at the first one
        ("exit-sigusr1 ... the game itself"); the signal was taken, so the game goes on and nothing is recorded."""
        self.assertEqual(self.run_to_end('chained'), 0)
        self.assertEqual([x.split('] ', 1)[1] for x in self.ledger()],
                         ['[exit] exit-test-chained (code 0): the library took 5 signals'])
        self.assertEqual(self.crash_files(), [])

    def test_a_write_nobody_reads_is_a_failed_write_and_not_the_games_end(self):
        """The site's report 1930: a game ended 0.7 s after its start with "exit-sigpipe". The write fails with EPIPE, the
        game goes on, and a program it starts has macOS's default back."""
        self.assertEqual(self.run_to_end('pipe'), 0)
        self.assertEqual([x.split('] ', 1)[1] for x in self.ledger()],
                         [f'[exit] exit-test-pipe (code 0): 2 writes failed with EPIPE, a child ended by signal {int(signal.SIGPIPE)}'])
        self.assertEqual(self.crash_files(), [])


QUIT_PROGRAM = r'''
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#include "crash_log.h"
/* A game's window as the frontends close it (shared/runtime/frontend.m windowWillClose:) */
@interface Closer : NSObject <NSWindowDelegate> @end
@implementation Closer
- (void)windowWillClose:(NSNotification *)n {
    const char *closeWhy = mng_window_close_reason((NSWindow *)n.object);
    mng_window_closed("the window closed: %s", closeWhy);
}
@end
int main(int argc, char **argv) {
    @autoreleasepool {
        crash_log_start();
        if (argc < 2) return 2;
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        if (!session) return 77;   /* no window server: nothing to test */
        CFRelease(session);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];   /* no Dock icon, never takes the focus */
        NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(-20000, -20000, 40, 40)
                                                  styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                    backing:NSBackingStoreBuffered defer:NO];
        Closer *closer = [Closer new];
        w.delegate = closer;
        w.releasedWhenClosed = NO;
        w.alphaValue = 0;
        [w orderFrontRegardless];
        /* the frontends' menu: Quit sends the window performClose: */
        NSMenu *bar = [NSMenu new], *app = [[NSMenu alloc] initWithTitle:@"Game"];
        NSMenuItem *top = [[NSMenuItem alloc] initWithTitle:@"Game" action:nil keyEquivalent:@""];
        top.submenu = app;
        [bar addItem:top];
        [app addItem:[[NSMenuItem alloc] initWithTitle:@"Settings" action:@selector(description) keyEquivalent:@","]];
        [app addItem:[[NSMenuItem alloc] initWithTitle:@"Quit Game" action:@selector(performClose:) keyEquivalent:@"q"]];
        for (NSMenuItem *item in app.itemArray) item.target = w;
        NSApp.mainMenu = bar;
        mng_game_window_runs();
        const char *what = argv[1];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 300 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
            if (!strcmp(what, "macos-quit")) [NSApp terminate:nil];
            else if (!strcmp(what, "own-quit")) mng_quit("exit-test-quit", "the test's own quit");
            else if (!strcmp(what, "menu")) [app performActionForItemAtIndex:1];
            else if (!strcmp(what, "command-q"))
                [bar performKeyEquivalent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
                    modifierFlags:NSEventModifierFlagCommand timestamp:0 windowNumber:w.windowNumber context:nil characters:@"q"
                    charactersIgnoringModifiers:@"q" isARepeat:NO keyCode:12]];
            else if (!strcmp(what, "nobody")) { [app performActionForItemAtIndex:0]; [w performClose:nil]; }
            else mng_exit(3, "exit-test-unknown", "%s", what);
        });
        [NSApp run];
    }
    return 9;
}
'''


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'builds a Mac program')
class AppKitQuit(ProgramRun, unittest.TestCase):
    """A quit is no crash (2026-12-14: three players' Quit came to the site as crashes). terminate: posts
    NSApplicationWillTerminateNotification (mng_quit_noted writes exit-macos-quit) and then closes the windows, inside an
    event of AppKit's own (type 13): the close nobody had named was taken for one nobody asked for, with a crash log."""

    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp(prefix='exit-quit-'))
        (cls.dir / 'quit.m').write_text(QUIT_PROGRAM)
        cls.exe = cls.dir / 'game'
        subprocess.run(['xcrun', 'clang', '-std=c11', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                        f'-I{ROOT / "shared/runtime"}', '-framework', 'AppKit', str(cls.dir / 'quit.m'), '-o', str(cls.exe)],
                       check=True)

    def quit(self, what):
        status = self.run_to_end(what)
        if status == 77:
            self.skipTest('no window server')
        self.assertEqual(status, 0)
        self.assertEqual(self.crash_files(), [], 'a quit is no crash: nothing goes to the site')
        return [x.split('] ', 1)[1] for x in self.ledger()]

    def test_macos_asking_to_quit_names_the_close(self):
        quit = '(the Dock\'s or menu\'s Quit, logout, shutdown, or an Apple event from another app)'
        self.assertEqual(self.quit('macos-quit'), [
            f'[exit] exit-macos-quit (code 0): macOS asked the app to quit {quit}',
            f'[exit] exit-close (code 0): the window closed: macOS asked the app to quit {quit}'])

    def test_the_apps_own_quit_names_the_close(self):
        self.assertEqual(self.quit('own-quit'), [
            "[exit] exit-test-quit (code 0): the test's own quit",
            "[exit] exit-close (code 0): the window closed: the app quit (exit-test-quit): the test's own quit"])

    def test_the_menus_quit_names_the_close(self):
        """92 of the site's crash reports are a window closed by neither a key nor a click (2026-12-22): the menu's Quit
        closes it, the reason was read off AppKit's current event, and that is an old one while a menu's action runs."""
        for how in ('menu', 'command-q'):
            with self.subTest(how=how):
                self.setUp()
                self.assertEqual(self.quit(how), ["[exit] exit-close (code 0): the window closed: the menu's Quit"])

    def test_a_close_nobody_asked_for_names_its_callers(self):
        """The menu was used before, for something else: that does not name the close."""
        if self.run_to_end('nobody') == 77:
            self.skipTest('no window server')
        fields, output, _ = self.crash()
        self.assertEqual(fields['why'], 'exit-close')
        line = output.strip().splitlines()[-1]
        # on a busy Mac AppKit may not have taken its first event yet (6 of 400 runs, 64 at a time)
        self.assertRegex(line, r'^\[exit\] exit-close \(code 0\): the window closed: nobody named a reason(; AppKit was handling '
                         r'an event of type \d+|, and AppKit was handling no event); the callers: \S.* __main_block_invoke _dispatch_')
        self.assertNotIn('NSNotificationCenter', line, 'the window closing itself is no caller')


if __name__ == '__main__':
    unittest.main()
