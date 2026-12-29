"""Build errors and game crashes to the site with their whole logs (tools/builder_jobs/error_reports.py,
shared/runtime/crash_log.h; user 2026-12-13: "奔溃错误 也发送到网站来， log要全", "每个游戏的 编译错误和游玩奔溃错误 都在
确定的目录吗？ … 每次启动launcher 或者每10分钟 有新错误 就可以自动上传了"): both wait in ~/Library/Logs/MacNativeGames,
one sender sends them, moves what went to sent/, keeps what could not go for the next time, and sends nothing with
its switch off. A real program built with crash_log.h leaves the crash file the sender reads."""
import base64
import gzip
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile
import time
import unittest

from tools.builder_jobs import build_errors as be
from tools.builder_jobs import error_reports as er

ROOT = Path(__file__).resolve().parents[1]
KEY = '0123456789abcdef0123456789abcdef'
REPORT = ('[totk] signal=000000000000000b\nfault=0000000000000010\npc=0000000300a1b2c4\n'
          'main offset=00000000001a2b3c\nframe lr=0000000300a1c000\nmain offset=00000000001a3000\n')


def unpack(b64):
    return gzip.decompress(base64.b64decode(b64)).decode()


class Sender:
    def __init__(self, ok=True):
        self.bodies, self.ok = [], ok

    def __call__(self, body, url):
        self.bodies.append(json.loads(json.dumps(body)))
        return self.ok


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.folder, self.logs, self.diag = self.tmp / 'support', self.tmp / 'Logs', self.tmp / 'Diagnostics'
        for d in (self.folder, self.logs, self.diag):
            d.mkdir()
        (self.folder / 'install-id.txt').write_text('a' * 32)

    def run_sender(self, sender, now=None):
        return er.send_pending(folder=self.folder, logs=self.logs, diagnostics=self.diag, url='https://x.test/v1/builderror',
                               send=sender, now=now or time.time() + 60)

    def crash_file(self, program='TOTK', at=None, output='line 1\nline 2\n', report=REPORT):
        at = int(at or time.time() - 120)
        d = self.logs / 'crashes'
        d.mkdir(exist_ok=True)
        path = d / f'{program}-{at}.txt'
        path.write_text(f'MNG crash report 1\nprogram: {program}\nwhy: signal\ntime: {at}\noutput: {len(output)} bytes, all below\n'
                        f'--- output ---\n{output}--- crash ---\n{report}')
        os.utime(path, (at + 1, at + 1))
        return path, at

    def ips(self, program='TOTK', bundle='org.macnativegames.totk', at=None, name=None):
        at = at or time.time() - 100
        path = self.diag / (name or f'{program}-{int(at)}.ips')
        path.write_text(json.dumps({'app_name': program, 'bundleID': bundle, 'app_version': '1.4.3'}) +
                        '\n{"exception": {"type": "EXC_BAD_ACCESS"}, "procPath": "/Users/bob/x"}\n')
        os.utime(path, (at, at))
        return path


class BuildErrors(Base):
    def test_the_whole_log_of_the_build_is_saved_then_sent_and_moved(self):
        work = self.tmp / 'work/logs'
        work.mkdir(parents=True)
        old = work / 'old-step.log'
        old.write_text('from an earlier build')
        os.utime(old, (1, 1))
        step, other = work / 'shader-translate.log', work / 'code.log'
        other.write_text('code step\n')
        step.write_text('x\n' * 100_000 + f'key {KEY}\n/Users/bob/game.nsp\nfailed\n')
        own = self.tmp / 'builder-app.log'
        own.write_text('1/4 code\n')
        log = er.whole_build_log(str(step), str(own), since=100)
        self.assertTrue(log.startswith('===== shader-translate.log ====='))
        self.assertIn('===== builder-app.log =====\n1/4 code', log)
        self.assertIn('===== code.log =====\ncode step', log)
        self.assertNotIn('earlier build', log)
        self.assertNotIn(KEY, log)
        self.assertNotIn('bob', log)
        fields = {'game': 'oot', 'kind': 'full', 'message': 'shader-translate failed'}
        path = er.queue_build(fields, log, logs=self.logs)
        self.assertEqual(path.parent, self.logs / 'build-errors')
        offline = Sender(ok=False)
        self.assertEqual(self.run_sender(offline), {'sent': 0, 'waiting': 1})
        self.assertTrue(path.exists())   # no network: it waits
        sender = Sender()
        self.assertEqual(self.run_sender(sender), {'sent': 1, 'waiting': 0})
        body = sender.bodies[0]
        self.assertEqual((body['type'], body['game']), ('build', 'oot'))
        self.assertEqual(unpack(body['log_gz']), log)
        self.assertTrue((self.logs / 'sent' / path.name).exists())
        self.assertEqual(self.run_sender(Sender()), {'sent': 0, 'waiting': 0})

    def test_off_sends_nothing_and_drops_what_waits(self):
        er.queue_build({'game': 'oot'}, 'log', logs=self.logs)
        (self.folder / be.OFF_FILE).write_text('off\n')
        sender = Sender()
        self.assertEqual(self.run_sender(sender), {'sent': 0, 'waiting': 0})
        self.assertEqual(sender.bodies, [])

    def test_a_long_log_keeps_its_end(self):
        text = ''.join(f'{i:08d} {os.urandom(24).hex()[:40]}\n' for i in range(200_000))
        got = unpack(er.packed(text))
        self.assertLessEqual(len(base64.b64decode(er.packed(text))), er.GZ_MAX)
        self.assertTrue(text.endswith(got))
        self.assertLess(len(got), len(text))

    def test_the_build_job_saves_then_starts_the_sender(self):
        src = (ROOT / 'tools/builder_jobs/build_job.py').read_text()
        self.assertIn('error_reports.queue_build(fields, error_reports.whole_build_log(failed_log, keep, start))', src)
        self.assertIn('error_reports.start_sending()', src)
        self.assertNotIn('build_errors.send(', src)


class Crashes(Base):
    def test_a_crash_goes_with_its_macos_report_once(self):
        path, at = self.crash_file(output=f'loading /Users/bob/x\nkey {KEY}\n')
        ips = self.ips(at=at + 3)
        sender = Sender()
        self.assertEqual(self.run_sender(sender), {'sent': 1, 'waiting': 0})
        body = sender.bodies[0]
        self.assertEqual((body['type'], body['game'], body['kind'], body['step']), ('crash', 'totk', 'signal', 'TOTK'))
        self.assertEqual(body['message'], 'signal 11 at main offset=00000000001a2b3c')
        self.assertTrue(body['detail'].startswith('[totk] signal='))
        self.assertEqual(body['app_version'], '1.4.3')
        whole = unpack(body['log_gz'])
        self.assertIn('--- output ---\nloading ~/x\nkey <hex>\n--- crash ---\n[totk] signal=', whole)
        self.assertIn('EXC_BAD_ACCESS', unpack(body['ips_gz']))
        self.assertNotIn('bob', unpack(body['ips_gz']))
        self.assertTrue((self.logs / 'sent' / path.name).exists())
        self.assertIn(ips.name, (self.logs / 'ips-sent.txt').read_text())
        again = Sender()
        self.run_sender(again)
        self.assertEqual(again.bodies, [])   # neither the crash nor its macOS report a second time

    def test_a_crash_only_macos_saw_goes_alone_others_apps_never(self):
        self.ips('Bananza', 'org.macnativegames.bananza')
        self.ips('Safari', 'com.apple.Safari')
        old = self.ips('TOTK', at=time.time() - (er.IPS_DAYS + 1) * 86400, name='TOTK-old.ips')
        sender = Sender()
        self.assertEqual(self.run_sender(sender)['sent'], 1)
        body = sender.bodies[0]
        self.assertEqual((body['game'], body['kind']), ('bananza', 'killed'))
        self.assertIn('no crash log', body['message'])
        self.assertIn('EXC_BAD_ACCESS', body['detail'])
        self.assertNotIn(old.name, (self.logs / 'ips-sent.txt').read_text())
        again = Sender()
        self.run_sender(again)
        self.assertEqual(again.bodies, [])

    def old_log_crash(self, why='signal'):
        """A crash file of before 2026-12-14 with the log on: its header and the log's path only. The run started at
        9,950 (uptime 50 s) and crashed at 10,000."""
        d = self.logs / 'crashes'
        d.mkdir(exist_ok=True)
        path = d / 'TOTK-10000.txt'
        path.write_text(f'MNG crash report 1\nprogram: TOTK\nwhy: {why}\ntime: 10000\nowner: user\nuptime: 50.0 s\n'
                        f'log: {self.tmp / "game.log"}\n')
        os.utime(path, (10000, 10000))
        return path

    def log(self, name, text, born=None):
        """A log; born: its birth time (macOS moves a file's birth time back to an earlier modification time)."""
        path = self.tmp / name
        path.write_text(text)
        if born is not None:
            os.utime(path, (born, born))
            if path.stat().st_birthtime != born:
                self.skipTest('this file system keeps no birth time')
            os.utime(path, (10001, 10001))
        return path

    def test_an_old_crash_file_reads_the_log_of_the_run_that_crashed(self):
        self.log('game.log', 'boot\nworld\n' + REPORT, born=9949)
        self.old_log_crash()
        sender = Sender()
        self.run_sender(sender)
        body = sender.bodies[0]
        self.assertEqual(body['step_log'], 'boot\nworld\n')
        self.assertIn('[totk] signal=', body['detail'])
        self.assertIn('--- output ---\nboot\nworld\n--- crash ---\n[totk]', unpack(body['log_gz']))

    def test_an_old_crash_file_reads_the_log_the_next_start_moved_aside(self):
        """games/totk/app/launcher.m moves the log to <name>.previous.log at each start with the log on."""
        self.log('game.previous.log', 'boot\nworld\n' + REPORT, born=9949)
        self.log('game.log', 'the next run\n')
        self.old_log_crash()
        sender = Sender()
        self.run_sender(sender)
        body = sender.bodies[0]
        self.assertEqual(body['step_log'], 'boot\nworld\n')
        self.assertNotIn('the next run', unpack(body['log_gz']))

    def test_an_old_crash_file_never_sends_another_runs_log(self):
        """2026-12-14: five reports went to the site with the output of the run being played when they were sent (the
        player had started the game again), and no crash in it. A log born after the crash, or one emptied and written
        again since the game's first start (a port's last-run.log), is not the crashed run's."""
        self.log('game.log', 'the next run\n')
        self.log('game.previous.log', 'a run before\n', born=5000)
        self.old_log_crash()
        sender = Sender()
        self.run_sender(sender)
        body = sender.bodies[0]
        self.assertEqual(body['step_log'], '')
        self.assertIn('a later start of the game replaced it', body['detail'])
        self.assertNotIn('the next run', unpack(body['log_gz']))
        self.assertNotIn('a run before', unpack(body['log_gz']))
        self.assertEqual(body['message'], 'signal')
        self.old_log_crash(why='exit-fail')
        again = Sender()
        self.run_sender(again)
        self.assertEqual(again.bodies[0]['message'], 'exit-fail: its log was replaced by a later start before this report was sent')

    def test_a_crash_only_macos_saw_names_its_reason(self):
        """2026-12-13: the site said "TOTK2 ended by macOS (no crash log)" while the report it carried said SIGABRT,
        abort() called: the reason macOS wrote goes into the message."""
        body = lambda d: json.dumps({'app_name': 'TOTK2'}) + '\n' + json.dumps(d)
        abort = body({'exception': {'type': 'EXC_CRASH', 'signal': 'SIGABRT'}, 'asi': {'libsystem_c.dylib': ['abort() called']}})
        self.assertEqual(er.ips_reason(abort), 'SIGABRT (EXC_CRASH): abort() called')
        killed = body({'exception': {'type': 'EXC_CRASH', 'signal': 'SIGKILL'},
                       'termination': {'namespace': 'JETSAM', 'indicator': 'per-process-limit'}})
        self.assertEqual(er.ips_reason(killed), 'SIGKILL (EXC_CRASH): JETSAM per-process-limit')
        self.assertEqual(er.ips_reason('not json'), '')
        path = self.diag / 'TOTK2-1.ips'
        path.write_text(abort.replace('"TOTK2"}', '"TOTK2", "bundleID": "org.macnativegames.totk2"}', 1))
        sender = Sender()
        self.run_sender(sender)
        self.assertEqual(sender.bodies[0]['message'], 'TOTK2 ended by macOS: SIGABRT (EXC_CRASH): abort() called (no crash log)')

    def test_where_macos_saw_it_when_the_report_has_no_offset(self):
        ips = (json.dumps({'app_name': 'TOTK2'}) + '\n' + json.dumps({'usedImages': [{'name': 'libsystem_kernel.dylib'}, {'name': 'libsystem_c.dylib'}, {'name': 'TOTK2'}],
               'threads': [{'frames': []}, {'triggered': True, 'frames': [{'imageIndex': 0, 'symbol': '__pthread_kill'}, {'imageIndex': 1, 'symbol': 'abort'},
                                                                           {'imageIndex': 2, 'symbol': '<deduplicated_symbol>', 'imageOffset': 4562876},
                                                                           {'imageIndex': 2, 'symbol': 'prog_stage_set'}]}]}))
        self.assertEqual(er.ips_location(ips), 'TOTK2+0x459fbc')
        path, at = self.crash_file(report='[totk] signal=0x000000000000000b\nfault=0x0000000000000000\npc=0x000000018d13ac14\n')
        (self.diag / f'TOTK-{at}.ips').write_text(ips.replace('TOTK2"}', 'TOTK", "bundleID": "org.macnativegames.totk"}', 1))
        os.utime(self.diag / f'TOTK-{at}.ips', (at + 2, at + 2))
        sender = Sender()
        self.run_sender(sender)
        self.assertEqual(sender.bodies[0]['message'], 'signal 11 at TOTK2+0x459fbc')

    def test_an_abort_names_its_first_frame_past_the_handler(self):
        report = ('[totk] host abort, call stack:\n0   TOTK   0x0000000100001000 abort_report + 20\n'
                  '1   libsystem_platform.dylib 0x000000018a1b2c3d _sigtramp + 56\n'
                  '2   libsystem_c.dylib  0x000000018b000000 abort + 128\n3   TOTK   0x0000000100002000 runtime_die + 44\n')
        self.assertEqual(er.crash_message('abort', report), 'abort at TOTK runtime_die')

    def test_a_crash_outside_the_games_modules_is_not_put_in_its_caller(self):
        """2026-12-22: reports 510, 901 and 950 crashed in the app's own code or at a wild address, and were listed as
        crashes in the game, at the place of the first game function below them."""
        crash = ('[totk] signal=0x000000000000000b\npc=0x0000000102d5c330\nlr=0x0000000102d5c32c\nx=0x0000000000000000\n'
                 'frame lr=0x0000000102d8193c\nframe lr=0x00000001218df970\nmain offset=0x00000000002db970\n')
        caller = ', called from main offset=0x00000000002db970'
        fields = {'program': 'TOTK', 'program at': '0x102c34000-0x1031e0000'}
        self.assertEqual(er.crash_message('signal', crash), 'signal 11 outside the game code' + caller)   # an older report
        self.assertEqual(er.crash_message('signal', crash, fields), 'signal 11 at TOTK+0x128330' + caller)
        self.assertEqual(er.crash_message('signal', crash, {**fields, 'program at': '0x200000000-0x200004000'}),
                         'signal 11 outside the game code' + caller)
        self.assertEqual(er.crash_message('signal', crash, fields, 'TOTK prog_stage_set'), 'signal 11 at TOTK prog_stage_set' + caller)
        inside = crash.replace('x=0x', 'main offset=0x0000000001141d30\nx=0x', 1)
        self.assertEqual(er.crash_message('signal', inside, fields), 'signal 11 at main offset=0x0000000001141d30')

    def test_a_second_threads_report_does_not_name_the_first(self):
        """crash_log.h crash_take_turn: a file may hold the reports of several threads. The message is the first one's."""
        first = '[totk] signal=0x000000000000000a\npc=0x0000000000000008\nx=0x0000000000000000\n'
        second = er.ANOTHER_THREAD + 'thread: W2 (id 7)\n[totk] signal=0x000000000000000b\nmain offset=0x00000000012d6394\n'
        self.assertEqual(er.crash_message('signal', first + second), 'signal 10')

    def test_a_fatal_exit_is_reported_by_its_reason(self):
        path, _ = self.crash_file(output='boot\n[totk-gfx] pool 7 overflow at 0x1234\n\n', report='')
        path.write_text(path.read_text().replace('why: signal', 'why: exit-die', 1))
        sender = Sender()
        self.run_sender(sender)
        body = sender.bodies[0]
        self.assertEqual((body['kind'], body['message']), ('exit-die', 'exit-die: [totk-gfx] pool 7 overflow at 0x1234'))
        self.assertEqual(body['detail'], 'boot\n[totk-gfx] pool 7 overflow at 0x1234\n')

    def test_a_line_another_thread_prints_after_the_reason_is_not_the_reason(self):
        """2026-12-21, reports 1137 and 1138: the controller's thread printed its line after the reason, and the site
        listed both under that line instead of the mods folder that stopped the start."""
        path, _ = self.crash_file(output='boot\n[totk] FAIL: the mods folder\n[exit] exit-fail (code 1): the mods folder\n'
                                         '[totk-input] a controller connected\n', report='')
        path.write_text(path.read_text().replace('why: signal', 'why: exit-fail', 1))
        sender = Sender()
        self.run_sender(sender)
        body = sender.bodies[0]
        self.assertEqual(body['message'], 'exit-fail: [exit] exit-fail (code 1): the mods folder')
        self.assertIn('a controller connected', body['detail'])

    def test_a_test_runs_crash_is_not_sent(self):
        path, _ = self.crash_file()
        path.write_text(path.read_text().replace('time: ', 'owner: claude\ntime: ', 1))
        sender = Sender()
        self.run_sender(sender)
        self.assertEqual(sender.bodies, [])
        self.assertFalse(path.exists())

    def test_off_sends_no_crash(self):
        self.crash_file()
        self.ips()
        (self.folder / er.CRASH_OFF).write_text('off\n')
        sender = Sender()
        self.assertEqual(self.run_sender(sender), {'sent': 0, 'waiting': 0})
        self.assertEqual(sender.bodies, [])

    def test_a_crash_file_still_being_written_waits(self):
        path, _ = self.crash_file(at=time.time())
        sender = Sender()
        er.send_pending(folder=self.folder, logs=self.logs, diagnostics=self.diag, send=sender, now=time.time())
        self.assertEqual(sender.bodies, [])
        self.assertTrue(path.exists())


@unittest.skipUnless(shutil.which('xcrun'), 'needs Xcode command line tools')
class CrashLogHeader(Base):
    """A program built with crash_log.h, its output thrown away as a player's game's is, crashes: the crash file has
    the output (oldest first, the first 256 KiB and the last 8 MiB of a longer one) and the report, and the sender reads
    it."""

    def build(self, lines, owner=None, controls=None, named='TOTK_SLOT_OWNER', app=None, commit=None):
        """The crash file of a run. app: the .app the program lies in, started as the ports' scripts start their game (a
        path from the folder they changed to); commit: what its launcher hands over."""
        src = self.tmp / 'crash.c'
        src.write_text(f'''#include "crash_log.h"
#include <signal.h>
static void handler(int num) {{ crash_log_begin("signal"); const char m[] = "[totk] signal=000000000000000b\\nmain offset=00000000001a2b3c\\n";
  write(2, m, sizeof m - 1); const char *c = getenv("TOTK_SOURCE_COMMIT"); dprintf(2, "the game says: %s\\n", c ? c : "(not recorded)");
  const char *n = getenv("TOTK_CODE_NUMBER"); dprintf(2, "its code: %s\\n", n ? n : "(not recorded)");
  signal(num, SIG_DFL); raise(num); }}
int main(void) {{
  int f = open("/dev/null", O_WRONLY); dup2(f, 1); dup2(f, 2); close(f);
  crash_log_start();
  /* this program waits for the ring's reader; a game's write end never does (test_a_full_pipe_never_holds_a_game_up):
     on a busy machine the reader falls behind, and the lines it misses would be lost, not kept in order (2026-12-14
     the CI's run of dc53be38 lost lines 66804-74992 of the 400,000 below) */
  fcntl(1, F_SETFL, fcntl(1, F_GETFL) & ~O_NONBLOCK);
  for (int i = 0; i < {lines}; i++) printf("line %d of the game's output\\n", i);
  fprintf(stderr, "last words\\n");
  usleep(200000);
  pthread_setname_np("GameWorker");
  signal(SIGSEGV, handler); raise(SIGSEGV); return 0; }}
''')
        game = app / 'Contents/Resources/game' if app else self.tmp
        exe = game / 'build/Crasher'
        exe.parent.mkdir(parents=True)
        subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "shared/runtime"}',
                        str(src), '-o', str(exe)], check=True, capture_output=True)
        home = self.tmp / 'home'
        home.mkdir()
        given = {named: owner, 'TOTK_CONTROLS': controls and str(controls), 'TOTK_SOURCE_COMMIT': commit}
        env = {k: v for k, v in os.environ.items() if k not in ('TOTK_SLOT_OWNER', 'PSV_SLOT_OWNER', *given)}
        r = subprocess.run(['build/Crasher'], env={**env, 'HOME': str(home), **{k: v for k, v in given.items() if v}},
                           cwd=game, capture_output=True)
        self.assertLess(r.returncode, 0)   # died of its signal
        (found,) = (home / 'Library/Logs/MacNativeGames/crashes').iterdir()
        return found

    def test_the_whole_output_and_the_report(self):
        path = self.build(2000)
        fields, output, report = er.parse_crash(path.read_text())
        self.assertEqual((fields['program'], fields['why']), ('Crasher', 'signal'))
        self.assertTrue(output.startswith('line 0 of'))
        self.assertTrue(output.endswith('line 1999 of the game\'s output\nlast words\n'))
        self.assertTrue(report.startswith('[totk] signal='))
        self.assertEqual(er.crash_message('signal', report), 'signal 11 at main offset=00000000001a2b3c')

    def app_of_commit(self, commit, number=None):
        app = self.tmp / 'A Game.app'
        (app / 'Contents').mkdir(parents=True)
        info = {'CFBundleName': 'A Game', 'MNGSourceRepo': '/r', **({'MNGSourceCommit': commit} if commit else {}), 'MNGWorkFolder': '/w',
                **({'MNGCodeNumber': number} if number else {})}
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(info))
        return app

    def test_the_commit_of_the_app(self):
        """2026-12-22: 151 of 578 reports did not say which code they were of, most of them the ports', whose launchers
        hand no commit to the game: it reads its app's Info.plist, and its own line and the HUD box have it then too."""
        fields, _, report = er.parse_crash(self.build(10, app=self.app_of_commit('0123abc')).read_text())
        self.assertEqual(fields.get('commit'), '0123abc')
        self.assertIn('the game says: 0123abc\n', report)
        self.assertIn('commit: 0123abc\n', er.crash_state(fields))   # at the top of what the site shows

    def test_the_number_of_the_app_s_code(self):
        """The settings panel shows it (user 2026-12-29: "显示 代码的 version"): read from the app also when its launcher hands
        the commit over (the Zelda games'), and none is made up."""
        for commit, app, said in ((None, self.app_of_commit('0123abc', '3460'), '3460'), ('89abcde', self.tmp / 'A Game.app', '3460'),
                                  ('89abcde', None, '(not recorded)')):
            with self.subTest(commit=commit, app=app):
                report = er.parse_crash(self.build(10, app=app, commit=commit).read_text())[2]
                self.assertIn(f'its code: {said}\n', report)
                self.assertIn(f'the game says: {commit or "0123abc"}\n', report)
                shutil.rmtree(self.tmp / 'home')
                shutil.rmtree(self.tmp / 'A Game.app/Contents/Resources', ignore_errors=True)

    def test_a_whole_hash_is_named_by_its_first_seven_digits(self):
        """A report's 32 hex digits and more are taken out before it is sent (build_errors.py): seven stay."""
        path = self.build(10, app=self.app_of_commit('0123abc' + 'd' * 33))
        fields, _, report = er.parse_crash(path.read_text())
        self.assertEqual(fields.get('commit'), '0123abc')
        self.assertIn('the game says: 0123abc\n', report)
        self.assertIn('\ncommit: 0123abc\n', be.clean(path.read_text()))

    def test_the_commit_a_launcher_hands_over(self):
        """The launchers whose game runs from a work folder: no Info.plist lies above the program."""
        fields, _, _ = er.parse_crash(self.build(10, commit='89abcde').read_text())
        self.assertEqual(fields.get('commit'), '89abcde')

    def test_no_commit_is_made_up(self):
        for app in (None, self.app_of_commit(None)):
            with self.subTest(app=app):
                self.assertNotIn('commit', er.parse_crash(self.build(10, app=app).read_text())[0])
                shutil.rmtree(self.tmp / 'home')
                shutil.rmtree(self.tmp / 'build', ignore_errors=True)

    def test_a_launcher_whose_game_runs_outside_the_app_hands_the_commit_over(self):
        found = []
        for launcher in sorted((ROOT / 'games').glob('*/app/launcher.m')):
            text = launcher.read_text()
            if re.search(r'objectForInfoDictionaryKey:@"\w+WorkFolder"', text):
                found.append(launcher.parts[-3])
                with self.subTest(game=found[-1]):
                    self.assertRegex(text, r'objectForInfoDictionaryKey:@"MNGSourceCommit"\];(?s:.{0,120})setenv\("TOTK_SOURCE_COMMIT"')
        self.assertLessEqual({'alc', 'by3', 'dread', 'pla', 'unicorn'}, set(found))

    def test_the_state_the_game_was_in(self):
        """2026-12-13: the first reports on the site needed another run to tell how long the game had run, which thread
        crashed, its memory and the player's picture settings."""
        data = self.tmp / 'data'
        data.mkdir()
        (data / 'graphics-output.txt').write_text('10\n')
        (data / 'graphics-aspect.txt').write_text('21:9')
        fields, _, report = er.parse_crash(self.build(10, controls=data / 'controls.txt').read_text())
        self.assertRegex(fields['uptime'], r'^\d+\.\d s$')
        self.assertRegex(fields['thread'], r'^GameWorker \(id \d+, main\)$')
        self.assertRegex(fields['memory'], r'^footprint \d+ MB, peak \d+ MB, Mac free \d+ MB, compressed \d+ MB$')
        self.assertEqual((fields['setting graphics-output.txt'], fields['setting graphics-aspect.txt']), ('10', '21:9'))
        self.assertNotIn('setting graphics-fov.txt', fields)
        state = er.crash_state(fields)
        self.assertTrue(state.startswith('uptime: '))
        self.assertIn('setting graphics-output.txt: 10\n', state)
        self.assertNotIn('program:', state)

    def test_registers_are_named(self):
        report = '[totk] signal=0xb\npc=0x1\nmain offset=0x2\n' + ''.join(f'x=0x{i:x}\n' for i in range(29)) + 'sp=0x9\nframe lr=0x3\n'
        named = er.name_registers(report)
        self.assertIn('\nx0=0x0\nx1=0x1\n', named)
        self.assertIn('\nx28=0x1c\nsp=0x9\n', named)
        self.assertNotIn('\nx=', named)
        self.assertEqual(er.name_registers('x=0x1\n'), 'x0=0x1\n')

    def test_a_test_run_is_marked(self):
        fields, _, _ = er.parse_crash(self.build(10, owner='claude').read_text())
        self.assertEqual(fields['owner'], 'claude')

    def test_a_test_run_of_pokemon_scarlet_is_marked(self):
        """Its runtime writes PSV_ where the others write TOTK_."""
        fields, _, _ = er.parse_crash(self.build(10, owner='claude', named='PSV_SLOT_OWNER').read_text())
        self.assertEqual(fields.get('owner'), 'claude')

    def logged(self, how, lines=2000):
        """The program with the log on (stdout and stderr a file, as the app's launcher makes it with TOTK_DEBUG_LOG):
        a crash whose handler ends as the loaders' do (mng_exit_signal), or an mng_abort whose abort_report ends the
        crash log before it raises SIGABRT again. The crash file, the log, and the exit status."""
        src = self.tmp / 'logged.c'
        src.write_text('''#include "crash_log.h"
#include <signal.h>
static void crash(int num, siginfo_t *info, void *context) {
  (void)info; (void)context;
  crash_log_begin("signal");
  const char m[] = "[totk] signal=000000000000000b\\nmain offset=00000000001a2b3c\\n";
  write(2, m, sizeof m - 1);
  mng_exit_signal(128 + num, "exit-crash", "a crash: the report above");
}
static void abort_report(int num) {
  (void)num;
  crash_log_begin("abort");
  const char m[] = "[totk] host abort, call stack:\\n1   Logged   0x0000000100003f00 the_caller + 12\\n";
  write(2, m, sizeof m - 1);
  crash_log_end(); signal(SIGABRT, SIG_DFL); raise(SIGABRT);
}
int main(int argc, char **argv) {
  if (argc < 3) return 2;
  int f = open(argv[1], O_WRONLY | O_CREAT | O_TRUNC, 0644); dup2(f, 1); dup2(f, 2); close(f);
  crash_log_start();
  for (int i = 0; i < 2000; i++) printf("line %d of the game's output\\n", i);
  fflush(stdout);
  fprintf(stderr, "last words\\n");
  struct sigaction a;
  memset(&a, 0, sizeof a);
  a.sa_sigaction = crash;
  a.sa_flags = SA_SIGINFO;
  sigemptyset(&a.sa_mask);
  sigaction(SIGSEGV, &a, NULL);
  signal(SIGABRT, abort_report);
  if (!strcmp(argv[2], "abort")) mng_abort("exit-test-abort", "a fatal error %d", 3);
  raise(SIGSEGV);
  return 0;
}
'''.replace('i < 2000', f'i < {lines}'))
        exe = self.tmp / 'Logged'
        subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "shared/runtime"}',
                        str(src), '-o', str(exe)], check=True, capture_output=True)
        home, log = self.tmp / 'home', self.tmp / 'game.log'
        home.mkdir()
        env = {k: v for k, v in os.environ.items() if k not in ('TOTK_SLOT_OWNER', 'TOTK_CONTROLS')}
        status = subprocess.run([str(exe), str(log), how], env={**env, 'HOME': str(home)}, capture_output=True).returncode
        (found,) = (home / 'Library/Logs/MacNativeGames/crashes').iterdir()
        return found, log, status

    def next_start(self, log):
        """What the app's launcher does at the next start with the log on (games/totk/app/launcher.m)."""
        log.rename(log.with_name('game.previous.log'))
        log.write_text('the next run\n')

    def test_with_the_log_on_the_crash_file_is_whole_by_itself(self):
        """2026-12-14: the crash file held only the log's path, read when the Launcher sent it minutes later; the
        player had started the game again by then, and the site got that run's output and no crash. Now the file
        takes the log's end at the crash and the handler's report at its end; the log keeps everything as before."""
        path, log, status = self.logged('signal')
        self.assertEqual(status, 139)
        fields, output, report = er.parse_crash(path.read_text())
        self.assertEqual((fields['why'], fields['log']), ('signal', str(log.resolve())))
        self.assertTrue(output.startswith('line 0 of'))
        self.assertTrue(output.endswith("line 1999 of the game's output\nlast words\n"))
        self.assertTrue(report.startswith('[totk] signal=000000000000000b\nmain offset=00000000001a2b3c\n'))
        self.assertIn('[exit] exit-crash (code 139): a crash: the report above', report)
        self.assertTrue(log.read_text().endswith(report), 'the log keeps the report too')
        self.next_start(log)
        body = er.crash_body(path)
        self.assertEqual(body['message'], 'signal 11 at main offset=00000000001a2b3c')
        self.assertTrue(body['step_log'].endswith('last words\n'))
        self.assertNotIn('the next run', unpack(body['log_gz']))

    def test_with_the_log_on_an_abort_keeps_its_reason_and_call_stack(self):
        path, log, status = self.logged('abort')
        self.assertEqual(status, -6)
        fields, output, report = er.parse_crash(path.read_text())
        self.assertEqual(fields['why'], 'exit-test-abort')
        self.assertEqual(output.splitlines()[-1], '[exit] exit-test-abort (code 134): a fatal error 3')
        self.assertIn('[totk] host abort, call stack:', report)
        self.next_start(log)
        body = er.crash_body(path)
        self.assertEqual(body['message'], 'exit-test-abort: [exit] exit-test-abort (code 134): a fatal error 3')
        self.assertIn('host abort, call stack', unpack(body['log_gz']))

    def said(self, lines):
        return ''.join(f"line {i} of the game's output\n" for i in range(lines)) + 'last words\n'

    def check_long(self, path, said):
        """Its beginning has the commit, the settings and the start's lines (2026-12-22: 35 reports of long games had
        only their last 8 MiB), its end what led to the crash; between them a line says how much is not there."""
        fields, output, _ = er.parse_crash(path.read_text())
        self.assertEqual(fields['output'], f'{len(said)} bytes, the first 256 KiB and the last 8 MiB below')
        first, left, last = re.split(r'\n--- (\d+) bytes left out ---\n', output)
        self.assertEqual((len(first), len(last)), (256 << 10, 8 << 20))
        self.assertEqual(len(first) + int(left) + len(last), len(said))
        self.assertTrue(said.startswith(first), 'the beginning is not the output\'s')
        self.assertTrue(said.endswith(last), 'the end is not the output\'s, in order')

    def test_a_long_output_keeps_its_beginning_and_its_last_8_mib_in_order(self):
        self.check_long(self.build(400_000), self.said(400_000))

    def test_a_long_log_does_too(self):
        self.check_long(self.logged('signal', 400_000)[0], self.said(400_000))

    def test_nothing_is_left_out_where_the_two_parts_meet(self):
        """An output longer than the last 8 MiB by less than the beginning kept is whole."""
        said = self.said(260_000)
        self.assertTrue(8 << 20 < len(said) < (8 << 20) + (256 << 10))
        for run in (self.build, lambda lines: self.logged('signal', lines)[0]):
            fields, output, _ = er.parse_crash(run(260_000).read_text())
            self.assertEqual(fields['output'], f'{len(said)} bytes, all below')
            self.assertTrue(output == said)
            shutil.rmtree(self.tmp / 'home')

    def test_a_full_pipe_never_holds_a_game_up(self):
        """The output's pipe: stdout and stderr both, its write end not blocking, so a reader that falls behind loses a
        line and never holds a game thread up (crash_log.h). The tests above clear the flag to wait for the reader."""
        src = self.tmp / 'pipe.c'
        src.write_text('''#include "crash_log.h"
int main(void) {
  int f = open("/dev/null", O_WRONLY); dup2(f, 1); dup2(f, 2); close(f);
  crash_log_start();
  struct stat out, err;
  if (fstat(1, &out) != 0 || fstat(2, &err) != 0) return 3;
  if (!S_ISFIFO(out.st_mode) || out.st_ino != err.st_ino || out.st_dev != err.st_dev) return 4;
  return fcntl(1, F_GETFL) & O_NONBLOCK ? 0 : 5;
}
''')
        exe = self.tmp / 'Pipe'
        subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "shared/runtime"}',
                        str(src), '-o', str(exe)], check=True, capture_output=True)
        home = self.tmp / 'home'
        home.mkdir()
        env = {k: v for k, v in os.environ.items() if k not in ('TOTK_SLOT_OWNER', 'TOTK_CONTROLS')}
        self.assertEqual(subprocess.run([str(exe)], env={**env, 'HOME': str(home)}, capture_output=True).returncode, 0)


class Wiring(unittest.TestCase):
    def test_every_loader_starts_and_writes_the_crash_log(self):
        loaders = sorted(ROOT.glob('games/*/runtime/loader.c'))
        self.assertGreater(len(loaders), 20)
        for loader in loaders:
            with self.subTest(loader=loader.parent.parent.name):
                header = loader.parent / 'crash_log.h'
                self.assertTrue(header.exists())
                self.assertEqual(header.resolve(), (ROOT / 'shared/runtime/crash_log.h').resolve())
                src = loader.read_text()
                self.assertIn('#include "crash_log.h"', src)
                # every install starts the ring, every crash handler starts the file before its report, every abort too
                self.assertEqual(src.count('crash_log_start();'), src.count('sigaction(SIGSEGV'))
                handlers = src.count('] signal=",num)') + src.count('] signal=", num)')
                self.assertEqual(src.count('crash_log_begin("signal");'), handlers)
                self.assertEqual(src.count('crash_log_begin("abort");'), src.count('static void abort_report('))
                # with the log on, the abort's call stack reaches the crash file before SIGABRT ends the game
                self.assertEqual(len(re.findall(r'crash_log_end\(\);\s*signal\(SIGABRT', src)), src.count('static void abort_report('))


if __name__ == '__main__':
    unittest.main()
