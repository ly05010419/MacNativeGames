"""New code reaches a released Launcher without a new Launcher (user 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用，
除非launcher有更新 才更新launcher"; until then a player got a fix only in a new Launcher of about 296 MB).

The real bundled_job.py, code_updates.py and code_package.py in a small signed app, against a server on this Mac that answers
as GitHub does: what a build runs with, what it downloads, and that nothing which is not whole, not signed as it must be or
not able to start is ever run."""
import fcntl
import importlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import unittest
from unittest import mock

from _repos import MAC, PORTING
import _code_updates as made
from _code_updates import ANYONE, Server, archive, write

sys.path.insert(0, str(MAC))
import bundled_job        # noqa: E402
import code_updates       # noqa: E402
import launcher_releases as releases   # noqa: E402

code_package = code_updates.code_package
make_app = importlib.import_module('tools.builder_app.make_app')
COMMITS = {1: 'a' * 40, 2: 'c' * 40, 3: 'd' * 40, 4: 'e' * 40}
PACKAGE = '/code/MNG-Code-2.mngcode'
# What stands for tools.builder_jobs in every code here: says which code ran it, and answers its own check
PROGRAM = '''import json, os, sys
commit = open(os.path.join(os.environ["MNG_REPO"], ".mng-source-commit")).read().strip()
if sys.argv[1:] == ["ready"]:
    print("getting ready")
    print(json.dumps({"ready": commit}))
else:
    print(json.dumps({"ran": commit, "args": sys.argv[1:], "repo": os.environ["MNG_REPO"], "newest": os.environ.get("MNG_NEWEST_CODE"),
                      "contributions": os.environ.get("MNG_CONTRIB_FOLDER"), "launcher": os.environ.get("MNG_LAUNCHER_VERSION")}))
'''


def games(number):
    return {'oot': f'{number:016x}', 'totk': 'f' * 16}


def record(number):
    return json.dumps({'schema': 1, 'commit': COMMITS[number], 'number': number, 'time': '2026-12-22T10:00:00+01:00', 'games': games(number)})


def code(root, number, files=None, base=None):
    """A folder of code number `number`: base's files (or a small first code), then files."""
    if base:
        shutil.copytree(base, root, symlinks=True)
    else:
        write(root, {'build_app.py': 'print("one")\n', 'tools/builder_jobs/__main__.py': PROGRAM, 'games/oot/shaders.tsv': 'a\tb\n' * 4000,
                     'games/oot/old.h': '#define OLD 1\n', 'games/ori/shared': ('->', '../oot'),
                     '.prebuilt/totk-native-v143': ('x', os.urandom(90_000))})
    return write(root, {'.mng-code.json': record(number), **(files or {})})


class LauncherCase(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.home = self.root / 'home'
        self.support = self.home / 'Library/Application Support/MacNativeGames/Builder'
        self.sources = self.support / 'sources'
        self.server = Server()
        self.addCleanup(self.server.close)
        self.app = self.root / 'MNG Launcher.app'
        self.resources = self.app / 'Contents/Resources'
        self.carried = code(self.root / 'one', 1)
        self.launcher()
        self.two = code(self.root / 'two', 2, {'build_app.py': 'print("two")\n', 'games/oot/old.h': None, 'tools/new.py': 'x = 2\n'}, self.carried)

    def launcher(self, signed=True, **info):
        """The Launcher, carrying the code in self.carried now; self.digest is its archive's SHA-256."""
        self.resources.mkdir(parents=True, exist_ok=True)
        self.digest = archive(self.carried, self.resources / 'source.tar.gz')
        for name in (*make_app.JOB_PROGRAMS, *make_app.UPDATE_PROGRAMS):   # what a release carries, and nothing else
            shutil.copy2(MAC / name, self.resources / name)
        commit = json.loads((self.carried / '.mng-code.json').read_text())['commit']
        said = {'CFBundleIdentifier': 'org.macnativegames.launcher', 'CFBundleExecutable': 'launcher', 'CFBundlePackageType': 'APPL',
                'CFBundleShortVersionString': '1.3.1', 'MNGSourceCommit': commit, 'MNGSourceArchiveSHA256': self.digest,
                'MNGCodeUpdates': [self.server.url + '/code/'], 'MNGCodeRequirement': ANYONE,
                'MNGLauncherReleases': 'owner/repo', 'MNGLauncherReleasesAPI': self.server.url + '/releases', **info}
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({k: v for k, v in said.items() if v is not None}))
        write(self.app / 'Contents', {'MacOS/launcher': ('x', '#!/bin/sh\n')})
        if signed:
            subprocess.run(['/usr/bin/codesign', '--force', '--sign', '-', str(self.app)],   # nested: not the app
                           check=True, capture_output=True)
        return self.digest

    def publish(self, number, new, carried=None, place='/code/', **about):
        """The code in the folder new as the published update `number`, for this Launcher unless carried says for which."""
        out = Path(tempfile.mkdtemp(dir=self.root))
        package, said = made.package(out, carried or {'1.3.1': (self.carried, self.digest)}, new, number=number,
                                     commit=COMMITS[number], games=games(number), **about)
        self.server.publish(out, place)
        return package, said

    def start(self, *args, **env):
        env = {**os.environ, 'HOME': str(self.home), 'PYTHONDONTWRITEBYTECODE': '1', 'MNG_LANG': 'en', **env}
        env.pop('PYTHONPATH', None)
        return subprocess.Popen([sys.executable, '-u', str(self.resources / 'bundled_job.py'), *map(str, args)], cwd=self.root,
                                env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)

    def job(self, *args, ok=0, **env):
        """(what the code's program said or None, the events, all of the output) of one job."""
        with self.start(*args, **env) as p:
            out, err = p.communicate(timeout=120)
        self.assertEqual(p.returncode, ok, err + out)
        said = [json.loads(line) for line in out.splitlines() if line.startswith('{')]
        return next((s for s in said if 'ran' in s), None), [s for s in said if 'event' in s], out + err

    def request(self, **fields):
        path = self.root / 'request.json'
        path.write_text(json.dumps(fields))
        return path

    def build(self, **env):
        return self.job('build', self.request(plan={'game': 'oot'}), **env)

    def newest(self):
        """What the update buttons are told (tools/builder_jobs/installed.py)."""
        return json.loads(self.job('apps')[0]['newest'])

    def installed(self):
        """The folders of code that are here, besides the carried one."""
        return sorted(p.name for p in self.sources.iterdir() if len(p.name) == 64 and p.name != self.digest)

    def leftovers(self):
        return sorted(p.name for p in self.sources.iterdir() if p.name.startswith(('.source-', '.code-')))

    def state(self):
        return json.loads((self.sources / 'code-check.json').read_text())

    def states(self, events):
        """The states the code events went through."""
        seen = [e['state'] for e in events if e['event'] == 'code']
        return [s for i, s in enumerate(seen) if i == 0 or seen[i - 1] != s]


class ABuild(LauncherCase):
    def test_gets_the_newest_code_and_runs_with_it(self):
        _, said = self.publish(2, self.two)
        ran, events, out = self.build()
        own = said['carried'][self.digest]
        self.assertEqual(ran['ran'], COMMITS[2])
        self.assertEqual(ran['args'][0], 'build')
        self.assertEqual(Path(ran['repo']), self.sources / own['tree'])
        self.assertEqual(self.states(events), ['looking', 'downloading', 'installing', 'ready'])
        last = [e for e in events if e.get('state') == 'downloading'][-1]
        self.assertEqual((last['done'], last['total']), (own['size'], own['size']))
        self.assertEqual({k: events[-1][k] for k in ('commit', 'number')}, {'commit': COMMITS[2], 'number': 2})
        self.assertIn('Code: cccccccccccc (downloaded since this Launcher)', out)
        # only this Launcher's part of the package was asked for
        self.assertEqual(self.server.ranges, [(PACKAGE, own['offset'], own['offset'] + own['size'] - 1)])
        folder = self.sources / own['tree']
        self.assertEqual((folder / 'build_app.py').read_text(), 'print("two")\n')
        self.assertFalse((folder / 'games/oot/old.h').exists())
        self.assertEqual(os.readlink(folder / 'games/ori/shared'), '../oot')
        self.assertTrue(os.access(folder / '.prebuilt/totk-native-v143', os.X_OK))
        self.assertEqual(self.leftovers(), [])
        # the code the Launcher carries is as it was
        self.assertEqual((self.sources / self.digest / 'build_app.py').read_text(), 'print("one")\n')

        # the next one asks whether there is newer code, and downloads nothing
        ran, events, _ = self.build()
        self.assertEqual((ran['ran'], self.states(events)), (COMMITS[2], ['looking']))
        self.assertEqual(self.server.hits, {'/code/code.zip': 2, PACKAGE: 1})

    def test_asks_every_time(self):
        """Published a minute after the last look: the next press has it."""
        self.publish(2, self.two)
        self.build()
        self.publish(3, code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, self.two))
        self.assertEqual(self.build()[0]['ran'], COMMITS[3])

    def test_other_jobs_download_nothing_and_run_the_newest_code_that_is_here(self):
        self.publish(2, self.two)
        others = ('apps', 'checks', 'tab', 'reports', 'classify')
        for job in others:
            ran, _, out = self.job(job)
            self.assertEqual(ran['ran'], COMMITS[1], job)
            self.assertEqual(len(out.splitlines()), 1, job)   # the window reads the job's JSON and nothing else
        self.assertEqual(self.server.hits, {})
        self.build()
        for job in others:
            self.assertEqual(self.job(job)[0]['ran'], COMMITS[2], job)

    def test_code_that_is_no_newer_is_not_taken(self):
        self.publish(2, self.two)
        self.build()
        self.server.files.clear()
        self.publish(1, code(self.root / 'older', 1, {'build_app.py': 'print("older")\n'}, self.carried))
        ran, events, _ = self.build()
        self.assertEqual((ran['ran'], self.states(events)), (COMMITS[2], ['looking']))

    def test_a_step_from_the_last_update_is_taken_when_it_is_smaller(self):
        big = os.urandom(400_000)
        two = write(self.two, {'games/oot/table.bin': big})
        self.publish(2, two)
        self.build()
        three = code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, two)
        _, said = self.publish(3, three, steps=[two])
        self.assertLess(said['steps'][0]['size'], 5000)
        self.assertGreater(said['carried'][self.digest]['size'], 400_000)
        self.server.ranges.clear()
        ran, _, _ = self.build()
        self.assertEqual(ran['ran'], COMMITS[3])
        self.assertEqual([last - first + 1 for _, first, last in self.server.ranges], [said['steps'][0]['size']])
        self.assertEqual((Path(ran['repo']) / 'games/oot/table.bin').read_bytes(), big)

    def test_a_step_that_does_not_come_out_whole_takes_the_longer_way(self):
        two = write(self.two, {'games/oot/table.bin': os.urandom(400_000)})
        self.publish(2, two)
        here = Path(self.build()[0]['repo'])
        self.publish(3, code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, two), steps=[two])
        (here / 'games/oot/table.bin').write_bytes(b'changed since')
        ran, _, _ = self.build()
        self.assertEqual(ran['ran'], COMMITS[3])
        self.assertEqual((Path(ran['repo']) / 'games/oot/table.bin').read_bytes(), (two / 'games/oot/table.bin').read_bytes())
        self.assertNotIn('refused', self.state())

    def test_a_carried_folder_that_was_changed_does_not_matter(self):
        """A file in the unpacked code was edited or deleted since: the app's own archive has it as it was."""
        self.publish(2, self.two)
        self.job('checks')
        write(self.sources / self.digest, {'games/oot/shaders.tsv': 'edited\n', 'games/oot/old.h': None})
        ran, _, _ = self.build()
        self.assertEqual(ran['ran'], COMMITS[2])
        self.assertEqual((Path(ran['repo']) / 'games/oot/shaders.tsv').read_text(), 'a\tb\n' * 4000)

    def test_two_at_once_download_it_once(self):
        self.publish(2, write(self.two, {'games/oot/table.bin': os.urandom(1_500_000)}))
        self.job('checks')
        self.server.slow = 0.05
        jobs = [self.start('build', self.request(plan={'game': 'oot'})) for _ in range(2)]
        outs = [p.communicate(timeout=120) for p in jobs]
        self.assertEqual([p.returncode for p in jobs], [0, 0], outs)
        for out, _ in outs:
            self.assertIn(f'"ran": "{COMMITS[2]}"', out)
        self.assertEqual(self.server.hits[PACKAGE], 1)
        self.assertEqual(sum('"state": "waiting"' in out for out, _ in outs), 1)

    def test_a_launcher_built_from_a_checkout_asks_nobody(self):
        self.launcher(MNGCodeUpdates=None, MNGLauncherReleases=None)
        self.publish(2, self.two)
        self.assertEqual(self.build()[0]['ran'], COMMITS[1])
        self.job('news')
        self.assertEqual(self.server.hits, {})


class WithoutTheNewest(LauncherCase):
    """What is not reached, not whole, not ours or not able to start leaves the code that is here in use, and says why."""
    def kept(self, words):
        ran, _, out = self.build()
        self.assertEqual(ran['ran'], COMMITS[1])
        self.assertIn(words, out)
        self.assertIn('Going on with the code that is here.', out)
        self.assertIn('Code: aaaaaaaaaaaa (the code this Launcher carries)', out)
        self.assertEqual(self.installed(), [])

    def test_no_network(self):
        self.launcher(MNGCodeUpdates=['http://127.0.0.1:9/code/'])
        self.kept('The newest code could not be fetched (127.0.0.1: curl 7 Failed to connect')
        self.assertIn('没能取到最新代码（127.0.0.1: curl 7', self.build(MNG_LANG='zh')[2])

    def test_nothing_published(self):
        """From a Launcher's release to the first code update, for every player: nothing has gone wrong, so nothing says so."""
        ran, events, out = self.build()
        self.assertEqual((ran['ran'], self.states(events)), (COMMITS[1], ['looking']))
        self.assertIn('Code: aaaaaaaaaaaa (the code this Launcher carries)', out)
        for words in ('could not be fetched', 'Going on with'):
            self.assertNotIn(words, out)
        self.launcher(MNGCodeUpdates=['http://127.0.0.1:9/code/', self.server.url + '/code/'])   # GitHub is not reached, the website is
        self.assertNotIn('could not be fetched', self.build()[2])

    def test_an_address_that_answers_with_a_page(self):
        self.server.files['/code/code.zip'] = b'<html>not found</html>'   # with a 200
        self.kept('The newest code could not be fetched')

    def test_code_that_was_taken_back(self):
        """The release is deleted when its code turns out bad: no button is blue for it, and an update says nothing of it."""
        self.publish(2, self.two)
        self.job('news')
        self.assertEqual(self.newest()['number'], 2)
        self.server.files.clear()
        self.job('news')
        self.assertEqual(self.newest()['number'], 1)
        ran, _, out = self.build()
        self.assertEqual(ran['ran'], COMMITS[1])
        self.assertNotIn('could not be fetched', out)

    def test_somebody_elses_signature(self):
        self.publish(2, self.two, sign=lambda bundle: made.sign(bundle, 'org.example.code'))
        self.kept('The newest code could not be fetched')
        self.assertNotIn(PACKAGE, self.server.hits)

    def test_a_launcher_without_a_signature(self):
        shutil.rmtree(self.app)
        self.launcher(signed=False)
        self.publish(2, self.two)
        self.kept('code signature cannot be read')
        self.assertEqual(self.server.hits, {})

    def test_a_download_that_was_damaged(self):
        _, said = self.publish(2, self.two)
        good, own = self.server.files[PACKAGE], said['carried'][self.digest]
        at = own['offset'] + own['size'] // 2
        self.server.files[PACKAGE] = good[:at] + bytes([good[at] ^ 1]) + good[at + 1:]
        self.kept('The download of the newest code was damaged')
        self.assertEqual(self.leftovers(), [])
        self.server.files[PACKAGE] = good
        self.assertEqual(self.build()[0]['ran'], COMMITS[2])   # not held against the code

    def test_a_download_that_stops_goes_on_where_it_stopped(self):
        _, said = self.publish(2, write(self.two, {'games/oot/table.bin': os.urandom(300_000)}))
        own = said['carried'][self.digest]
        self.server.cut[PACKAGE] = 100_000
        self.assertEqual(self.build()[0]['ran'], COMMITS[2])
        first, last = own['offset'], own['offset'] + own['size'] - 1
        self.assertEqual(self.server.ranges, [(PACKAGE, first, last), (PACKAGE, first + 100_000, last)])

    def test_a_server_that_knows_no_ranges(self):
        """Any server may send all of a file whatever part is asked for (RFC 9110, 14.2), and which one stands behind an address
        can change; only another Launcher could teach a Launcher that."""
        _, said = self.publish(2, write(self.two, {'games/oot/table.bin': os.urandom(3_000_000)}))
        own = said['carried'][self.digest]
        self.server.no_ranges = True
        self.server.cut[PACKAGE] = own['offset'] + own['size'] // 2   # the first time not all of it comes
        self.server.slow = 0.02
        ran, events, _ = self.build()
        self.assertEqual((ran['ran'], self.server.ranges, self.leftovers()), (COMMITS[2], [], []))
        told = [(e['done'], e['total']) for e in events if e.get('state') == 'downloading']
        self.assertIn(own['offset'] + own['size'], [total for _, total in told])   # what really comes down the line
        self.assertEqual(told[-1], (own['size'], own['size']))

    def test_a_login_page_instead_of_the_download_is_no_part_of_it(self):
        _, said = self.publish(2, write(self.two, {'games/oot/table.bin': os.urandom(300_000)}))
        own = said['carried'][self.digest]
        page = b'<html>Welcome to our Wi-Fi</html>'.ljust(own['offset'] + 1000)
        self.server.instead[PACKAGE] = [page, page]
        self.assertEqual(self.build()[0]['ran'], COMMITS[2])
        self.assertEqual(self.server.ranges, [(PACKAGE, own['offset'], own['offset'] + own['size'] - 1)])

    def test_code_that_does_not_start_is_not_tried_again_for_a_day(self):
        broken = write(self.two, {'tools/builder_jobs/__main__.py': 'import nothing_of_that_name\n'})
        self.publish(2, broken)
        self.kept("does not start on this Mac (ModuleNotFoundError: No module named 'nothing_of_that_name')")
        self.kept('does not start on this Mac')
        self.assertEqual(self.server.hits[PACKAGE], 1)
        self.assertEqual(self.newest()['number'], 1)   # no button turns blue for it
        # a later one is tried, and tomorrow this one again (a full disk is not the code's fault)
        self.publish(3, code(self.root / 'three', 3, {'tools/builder_jobs/__main__.py': PROGRAM}, broken))
        self.assertEqual(self.build()[0]['ran'], COMMITS[3])
        conf = code_updates.settings(self.resources)
        self.assertIsNotNone(code_updates.refused(self.support, conf, COMMITS[2]))
        self.assertIsNone(code_updates.refused(self.support, conf, COMMITS[2], now=time.time() + 90000))

    def test_code_that_is_not_what_was_announced(self):
        self.publish(2, write(self.two, {'.mng-code.json': record(3)}))
        self.kept('is not the one that was announced')

    def test_code_for_newer_launchers_only(self):
        self.publish(2, self.two, carried={'1.4.0': (self.carried, 'b' * 64)})
        self.kept('needs a newer MNG Launcher')
        self.assertIsNone(self.state()['code'])
        self.assertEqual(self.newest()['number'], 1)

    def test_a_format_of_the_future(self):
        with mock.patch.object(made.code_package, 'FORMAT', 2):
            self.publish(2, self.two)
        self.kept('needs a newer MNG Launcher')

    def test_an_update_that_could_change_nothing_says_so(self):
        """The app was made with the code that is here, newer code is known and cannot be had: minutes of work for nothing."""
        self.publish(2, self.two)
        self.job('news')
        del self.server.files[PACKAGE]
        app = self.root / 'Ocarina.app'
        write(app, {'Contents/Info.plist': plistlib.dumps({'MNGSourceCommit': COMMITS[1][:7]})})
        ran, events, _ = self.job('build', self.request(update=str(app)), ok=2)
        self.assertIsNone(ran)
        self.assertEqual((events[-1]['event'], events[-1]['ok']), ('done', False))
        self.assertIn('would change nothing', events[-1]['message'])
        self.assertIn('.mngcode', events[-1]['message'])
        # anything else than a plain update, and an app made with other code, goes on with the code that is here
        self.assertEqual(self.job('build', self.request(update=str(app), shaders=True))[0]['ran'], COMMITS[1])
        self.assertEqual(self.job('build', self.request(update=str(app), work='/elsewhere'))[0]['ran'], COMMITS[1])
        write(app, {'Contents/Info.plist': plistlib.dumps({'MNGSourceCommit': 'f' * 7})})
        self.assertEqual(self.job('build', self.request(update=str(app)))[0]['ran'], COMMITS[1])

    def test_cancelling_a_download_keeps_what_came(self):
        _, said = self.publish(2, write(self.two, {'games/oot/table.bin': os.urandom(3_000_000)}))
        self.job('checks')
        # a shell's background job ignores SIGINT and hands that on: run so, the tests started a job no signal cancels
        self.addCleanup(signal.signal, signal.SIGINT, signal.signal(signal.SIGINT, signal.default_int_handler))
        self.server.slow = 0.1
        with self.start('build', self.request(plan={'game': 'oot'})) as p:
            line = ''
            while '"downloading"' not in line or '"done": 0,' in line:
                line = p.stdout.readline()
                self.assertTrue(line, 'the job ended before its download')
            p.send_signal(signal.SIGINT)
            out, err = p.communicate(timeout=20)
        done = json.loads(out.strip().splitlines()[-1])
        self.assertEqual((p.returncode, done['event'], done['ok'], done['cancelled']), (130, 'done', False, True), err)
        self.assertNotIn('Traceback', err)
        self.assertEqual(self.installed(), [])
        (part,) = self.leftovers()
        have = (self.sources / part).stat().st_size
        self.assertGreater(have, 0)
        self.server.slow = 0
        self.server.ranges.clear()
        self.assertEqual(self.build()[0]['ran'], COMMITS[2])
        (_, first, _), = self.server.ranges
        self.assertEqual(first, said['carried'][self.digest]['offset'] + have)


class TheBuildPage(LauncherCase):
    """It asks for the newest code when it opens: the player's files are read by the code that will build them."""
    def test_gets_it_for_every_job_after_it(self):
        self.publish(2, self.two)
        for new in (True, False):
            _, events, _ = self.job('code')
            self.assertEqual({k: events[-1][k] for k in ('event', 'ok', 'new', 'number')}, {'event': 'done', 'ok': True, 'new': new, 'number': 2})
        self.assertEqual(self.job('classify')[0]['ran'], COMMITS[2])
        self.assertEqual(self.server.hits[PACKAGE], 1)

    def test_without_a_network_the_code_that_is_here_goes_on(self):
        self.assertEqual({k: self.job('code')[1][-1][k] for k in ('ok', 'new', 'number')}, {'ok': True, 'new': False, 'number': 1})   # none is out
        self.launcher(MNGCodeUpdates=['http://127.0.0.1:9/code/'])
        _, events, _ = self.job('code', ok=1)
        self.assertFalse(events[-1]['ok'])
        self.assertRegex(events[-1]['message'], r'^The newest code could not be fetched \(.+\)\. Going on with the code that is here\.$')
        self.assertEqual(self.job('classify')[0]['ran'], COMMITS[1])


class WhatAJobIsTold(LauncherCase):
    def test_the_contribution_files_are_beside_the_games_folders(self):
        """Not in the code's folder, which goes when nothing needs that code any more (tools/builder_jobs/old_sources.py)."""
        ran, _, _ = self.job('build', self.request(plan={'game': 'oot'}))
        self.assertEqual(ran['contributions'], str(self.home / 'Library/Application Support/MacNativeGames/shader-list-contribution'))

    def test_reports_name_the_code_they_are_about(self):
        self.publish(2, self.two)
        self.assertEqual(self.job('reports', MNG_LAUNCHER_VERSION='1.3.1')[0]['launcher'], '1.3.1')
        self.build()
        for window, reported in (('1.3.1', '1.3.1 code 2'), ('', '1.3.1 code 2'), ('dev 90d8d964', 'dev 90d8d964 code 2')):
            said = self.job('reports', MNG_LAUNCHER_VERSION=window)[0]['launcher']
            self.assertEqual(said, reported)
            self.assertRegex(said, r'^[0-9A-Za-z._ -]{1,32}$')   # what the site takes (shader-inbox lib/builderrors.js)


class ADroppedPackage(LauncherCase):
    """For a player whose network does not reach GitHub: the same file, from anywhere, dropped on the window."""
    def setUp(self):
        super().setUp()
        self.package, self.said = self.publish(2, self.two)
        self.server.files.clear()   # no address answers

    def test_is_used_by_every_job_after_it(self):
        dropped = self.root / 'Downloads/MNG-Code-2 (1).mngcode'   # a browser's second copy
        dropped.parent.mkdir()
        shutil.copy2(self.package, dropped)
        _, events, _ = self.job('code', dropped)
        self.assertEqual(self.states(events), ['looking', 'installing', 'ready'])
        self.assertEqual({k: events[-1][k] for k in ('event', 'ok', 'new', 'number')}, {'event': 'done', 'ok': True, 'new': True, 'number': 2})
        self.assertEqual(self.build()[0]['ran'], COMMITS[2])
        self.assertEqual(self.state()['code']['notes'], self.said['notes'])
        self.assertEqual(self.leftovers(), [])
        _, events, _ = self.job('code', dropped)   # once more: nothing to do
        self.assertEqual({k: events[-1][k] for k in ('ok', 'new', 'number')}, {'ok': True, 'new': False, 'number': 2})

    def test_the_window_goes_on_telling_what_it_brings(self):
        """The maintainer takes a package this way before it is out: until then the addresses have none, or the last one."""
        def told():
            self.job('news')
            return (self.state()['code'] or {}).get('number')
        three, _ = self.publish(3, code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, self.two))
        self.publish(2, self.two)
        self.assertEqual(told(), 2)
        self.server.files.clear()
        self.assertEqual(told(), None)   # taken back, and not here
        self.job('code', three)
        self.assertEqual(told(), 3)
        self.publish(2, self.two)
        self.assertEqual(told(), 3)
        self.publish(4, code(self.root / 'four', 4, {'build_app.py': 'print("four")\n'}, self.two))
        self.assertEqual(told(), 4)

    def refused(self, package, words):
        _, events, _ = self.job('code', package, ok=1)
        self.assertEqual((events[-1]['event'], events[-1]['ok']), ('done', False))
        self.assertIn(words, events[-1]['message'])
        self.assertEqual((self.installed(), self.leftovers()), ([], []))

    def test_that_is_something_else(self):
        other = self.root / 'other.mngcode'
        other.write_bytes(b'not a package')
        self.refused(other, 'other.mngcode is not a code update of MNG Launcher')

    def test_that_cannot_be_read(self):
        self.refused(self.root / 'gone.mngcode', 'gone.mngcode cannot be read (No such file or directory).')
        kept = self.root / 'kept.mngcode'   # as a file in a folder macOS keeps from the Launcher
        shutil.copy2(self.package, kept)
        kept.chmod(0)
        self.refused(kept, 'kept.mngcode cannot be read (Permission denied).')
        (self.root / 'folder.mngcode').mkdir()
        self.refused(self.root / 'folder.mngcode', 'folder.mngcode cannot be read (Is a directory).')

    def test_with_no_room_for_it(self):
        """The disk is full while the code is put in place: said in the window's words, and nothing half made is left."""
        said = []
        with mock.patch.object(bundled_job, 'announce', lambda event, **fields: said.append((event, fields))), \
                mock.patch.object(code_updates, 'make', side_effect=OSError(28, 'No space left on device', '/x')):
            carried = bundled_job.prepare(self.resources, self.support)
            conf = code_updates.settings(self.resources)
            self.assertEqual(bundled_job.get_code(self.package, self.resources, self.support, conf, carried), 1)
        self.assertEqual(said[-1], ('done', {'ok': False, 'message': 'The newest code could not be put in place (No space left on device).'}))
        self.assertEqual(self.installed(), [])

    def test_that_somebody_else_signed(self):
        package, _ = made.package(self.root / 'theirs', {'1.3.1': (self.carried, self.digest)}, self.two, number=2, commit=COMMITS[2],
                                  sign=lambda bundle: made.sign(bundle, 'org.example.code'))
        self.refused(package, 'is not a code update of MNG Launcher')

    def test_that_was_cut_off_or_damaged(self):
        whole, own = self.package.read_bytes(), self.said['carried'][self.digest]
        bad = self.root / 'bad.mngcode'
        bad.write_bytes(whole[:-5000])
        self.refused(bad, 'or it is damaged: download it again')
        at = own['offset'] + own['size'] // 2
        bad.write_bytes(whole[:at] + bytes([whole[at] ^ 1]) + whole[at + 1:])
        self.refused(bad, 'bad.mngcode is damaged: download it again')

    def test_for_another_launcher(self):
        package, _ = made.package(self.root / 'theirs', {'1.4.0': (self.carried, 'b' * 64)}, self.two, number=2, commit=COMMITS[2])
        self.refused(package, 'needs a newer MNG Launcher')

    def test_that_is_older_than_what_is_known_leaves_the_news(self):
        self.publish(3, code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, self.two))
        self.job('news')
        self.job('code', self.package)
        self.assertEqual(self.state()['code']['number'], 3)
        self.assertEqual(self.newest()['number'], 3)


class News(LauncherCase):
    def test_what_is_out_is_kept_for_the_window(self):
        image = 'MNG-Launcher-1.4.0-macOS-arm64.dmg'
        self.server.files['/releases'] = json.dumps([{'tag_name': 'launcher-v1.4.0', 'assets': [{
            'name': image, 'browser_download_url': f'https://github.com/owner/repo/releases/download/launcher-v1.4.0/{image}'}]}]).encode()
        _, said = self.publish(2, self.two, notes=[made.note(2, zh='树不再变黑', en='Trees are no longer black')])
        for _ in range(2):
            _, _, out = self.job('news')
        self.assertEqual(json.loads(out), {'code': 2, 'here': 1})   # one line, nothing else
        self.assertEqual(json.loads((self.sources / 'update-check.json').read_text())['launcher']['version'], '1.4.0')
        state = self.state()
        self.assertEqual((state['for'], state['carried']), (self.digest, 1))
        self.assertEqual(state['code'], {key: said[key] for key in ('commit', 'number', 'time', 'games', 'notes')})
        # GitHub answers its release list only so often; the statement is a file and is asked for every time
        self.assertEqual(self.server.hits, {'/releases': 1, '/code/code.zip': 2})
        self.assertEqual(self.installed(), [])

    def test_the_update_buttons_are_told_what_an_update_would_bring(self):
        self.assertEqual(self.newest()['number'], 1)
        self.publish(2, self.two)
        self.job('news')
        self.assertEqual(self.newest(), {'commit': COMMITS[2], 'number': 2, 'games': games(2)})

    def test_what_another_launcher_was_told_is_not_ours(self):
        self.publish(2, self.two)
        self.job('news')
        write(self.carried, {'tools/more.py': 'x = 1\n'})
        self.launcher()
        self.assertEqual(self.newest()['number'], 1)

    def test_no_network_is_no_error(self):
        self.launcher(MNGCodeUpdates=['http://127.0.0.1:9/code/'], MNGLauncherReleasesAPI='http://127.0.0.1:9/releases')
        _, _, out = self.job('news')
        self.assertIn('Launcher releases: ', out)
        self.assertIn('Code: ', out)
        self.assertIn('{"code": 1, "here": 1}', out)


class Addresses(LauncherCase):
    def conf(self, *addresses):
        self.launcher(MNGCodeUpdates=list(addresses))
        return code_updates.settings(self.resources)

    def test_the_second_is_asked_only_when_the_first_does_not_answer(self):
        self.publish(2, self.two)
        self.publish(2, self.two, place='/other/')
        conf = self.conf(self.server.url + '/code/', self.server.url + '/other/')
        self.assertEqual([address for address, _ in code_updates.ask(conf)], [self.server.url + '/code/'])
        self.assertEqual(self.server.hits, {'/code/code.zip': 1})
        self.server.files.pop('/code/code.zip')
        started = time.monotonic()
        self.assertEqual([address for address, _ in code_updates.ask(conf)], [self.server.url + '/other/'])
        self.assertLess(time.monotonic() - started, 2)   # one that answers "not here" is not waited for

    def test_one_that_never_answers_costs_a_moment_and_leaves_nothing(self):
        silent = socket.create_server(('127.0.0.1', 0))
        self.addCleanup(silent.close)
        self.publish(2, self.two)
        conf = self.conf(f'http://127.0.0.1:{silent.getsockname()[1]}/code/', self.server.url + '/code/')
        temp = self.root / 'tmp'
        temp.mkdir()
        started = time.monotonic()
        with mock.patch.multiple(code_updates, HEAD_START=0.3, GRACE=0.3, ASK=3), mock.patch.object(tempfile, 'tempdir', str(temp)):
            (address, said), = code_updates.ask(conf)
            self.assertLess(time.monotonic() - started, 2.5)
        self.assertEqual((address, said['number']), (self.server.url + '/code/', 2))
        time.sleep(3)   # the silent one's curl has given up by now
        self.assertEqual(list(temp.iterdir()), [])

    def test_the_newest_answer_counts(self):
        """The first one is slow today, the second one is behind it."""
        behind = Server()
        self.addCleanup(behind.close)
        self.publish(2, self.two)
        behind.files = dict(self.server.files)
        self.publish(3, code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, self.two))
        self.server.slow = 0.6
        with mock.patch.object(code_updates, 'HEAD_START', 0.1):
            answers = code_updates.ask(self.conf(self.server.url + '/code/', behind.url + '/code/'))
        self.assertEqual([said['number'] for _, said in answers], [3, 2])

    def test_a_download_that_fails_at_one_goes_on_at_the_other(self):
        conf = self.conf(self.server.url + '/code/', self.server.url + '/other/')
        _, said = self.publish(2, self.two)
        for name in ('code.zip', 'MNG-Code-2.mngcode'):
            self.server.files['/other/' + name] = self.server.files['/code/' + name]
        del self.server.files[PACKAGE]
        carried = bundled_job.prepare(self.resources, self.support)
        folder = code_updates.fetch(self.support, conf, carried, None, [(address, said) for address in conf['addresses']],
                                    lambda state, **fields: None)
        self.assertEqual(folder.name, said['carried'][self.digest]['tree'])
        self.assertEqual(self.server.hits, {PACKAGE: 1, '/other/MNG-Code-2.mngcode': 1})

    def test_a_download_that_fails_goes_on_at_one_that_was_not_asked(self):
        """GitHub's few KB come, its many MB do not: the second address, which nobody had to ask, has the package too."""
        self.conf(self.server.url + '/code/', self.server.url + '/other/')
        self.publish(2, self.two)
        self.server.files['/other/MNG-Code-2.mngcode'] = self.server.files.pop(PACKAGE)
        self.assertEqual(self.build()[0]['ran'], COMMITS[2])
        self.assertEqual(self.server.hits, {'/code/code.zip': 1, PACKAGE: 1, '/other/MNG-Code-2.mngcode': 1})

    def test_when_every_address_fails_the_first_ones_reason_is_told(self):
        self.conf(self.server.url + '/code/', 'http://127.0.0.1:9/other/')
        self.publish(2, self.two)
        del self.server.files[PACKAGE]
        ran, _, out = self.build()
        self.assertEqual(ran['ran'], COMMITS[1])
        self.assertIn('The download of the newest code stopped (curl: (22) The requested URL returned error: 404)', out)


class Trust(LauncherCase):
    def requirement(self, team, said=ANYONE):
        conf = {**code_updates.settings(self.resources), 'requirement': said}
        with mock.patch.object(code_updates.launcher_update, 'signing', lambda app: {'team': team}):
            return code_updates.requirement(conf)

    def test_a_released_launcher_takes_only_its_own_teams_code(self):
        wanted = self.requirement('ABCDE12345')
        for words in ('identifier "org.macnativegames.code"', 'anchor apple generic', 'certificate leaf[subject.OU] = "ABCDE12345"'):
            self.assertIn(words, wanted)
        self.assertNotIn(' or ', wanted)
        self.assertEqual(wanted, self.requirement('ABCDE12345', None))   # what its Info.plist says besides counts for nothing
        package, _ = self.publish(2, self.two)
        code_package.read_statement(package, ANYONE, self.root)
        with self.assertRaises(code_package.PackageError):   # codesign reads the requirement; an ad-hoc signature has no team
            code_package.read_statement(package, wanted, self.root)

    def test_a_team_that_is_none(self):
        for team, said in (('x" or anchor apple', ANYONE), ('', None)):
            with self.assertRaises(code_updates.CodeError, msg=team):
                self.requirement(team, said)


class WhatIsHere(LauncherCase):
    def test_an_update_made_for_another_launcher_is_made_once(self):
        """The folder an update gives may be the same one for two Launchers: nothing in it says for which it was made."""
        self.publish(2, self.two)
        self.build()
        (tree,), first = self.installed(), self.digest
        write(self.carried, {'docs/more.md': 'more\n'})
        self.launcher()
        self.server.files.clear()
        self.assertEqual(self.build()[0]['ran'], COMMITS[1])   # nobody said that it is one for this Launcher
        self.server.hits.clear()
        self.publish(2, self.two)
        self.assertEqual(self.build()[0]['ran'], COMMITS[2])
        self.assertNotIn(PACKAGE, self.server.hits)
        self.assertEqual(json.loads((self.sources / tree / '.mng-code-update.json').read_text()), {'carried': [first, self.digest]})

    def test_a_newer_launcher_runs_the_code_it_carries(self):
        self.publish(2, self.two)
        self.build()
        self.carried = code(self.root / 'three', 3, {'build_app.py': 'print("three")\n'}, self.two)
        self.launcher()
        self.assertEqual(self.job('checks')[0]['ran'], COMMITS[3])

    def test_a_running_job_holds_its_code(self):
        self.job('checks')
        code_updates.hold(self.sources / self.digest)
        self.addCleanup(lambda: code_updates._held.pop().close())
        with (self.sources / self.digest / '.ready').open() as other, self.assertRaises(OSError):
            fcntl.flock(other, fcntl.LOCK_EX | fcntl.LOCK_NB)

    def test_an_update_shares_with_the_carried_code_what_it_does_not_change(self):
        """350 MB of code of which an update changes a few: the same blocks on the disk (an APFS clone), not a second copy."""
        def block(path):   # where the file's first byte is on the disk (fcntl.h: F_LOG2PHYS_EXT, struct log2phys)
            with open(path, 'rb') as f:
                return struct.unpack('=Iqq', fcntl.fcntl(f, 65, struct.pack('=Iqq', 0, 4096, 0)))[2]
        write(self.carried, {'games/oot/table.bin': os.urandom(1_000_000)})
        self.launcher()
        self.publish(2, write(self.two, {'games/oot/table.bin': (self.carried / 'games/oot/table.bin').read_bytes()}))
        self.job('checks')
        subprocess.run(['/bin/sync'], check=True)
        folder = Path(self.build()[0]['repo'])
        one, two = (folder.parent / self.digest / 'games/oot/table.bin'), folder / 'games/oot/table.bin'
        self.assertNotEqual(one.stat().st_ino, two.stat().st_ino)
        self.assertEqual(block(one), block(two))


    def test_a_folder_that_is_no_update_is_not_run(self):
        """Launchers 1.0.2 to 1.1.1 downloaded whole sources, signed another way: they may still be here."""
        self.job('checks')
        old = code(self.sources / ('d' * 64), 3, {'.ready': 'd' * 64 + '\n', '.mng-source-commit': COMMITS[3] + '\n', '.mng-source.json': '{}'})
        self.assertTrue((old / 'tools/builder_jobs/__main__.py').is_file())
        for job in ('build', 'checks', 'apps'):
            self.assertEqual(self.job(job)[0]['ran'], COMMITS[1], job)


class ARelease(unittest.TestCase):
    """What make_app.py puts into a released Launcher for all this."""
    def test_names_where_newer_code_is(self):
        said = make_app.release_settings()
        self.assertEqual(said['MNGCodeUpdates'], ['https://github.com/ly05010419/MacNativeGames/releases/download/code/',
                                                  'https://mac-native-games.com/code/'])
        self.assertNotIn('MNGCodeRequirement', said)   # the tests' alone
        self.assertNotIn('MNGCodeUpdates', make_app.info(PORTING))   # one built from a checkout runs the checkout

    def test_opens_a_dropped_or_double_clicked_code_update(self):
        info = make_app.info(PORTING)
        (kind,), (document,) = info['UTExportedTypeDeclarations'], info['CFBundleDocumentTypes']
        self.assertEqual(kind['UTTypeTagSpecification']['public.filename-extension'], [code_package.SUFFIX.lstrip('.')])
        self.assertEqual(document['LSItemContentTypes'], [kind['UTTypeIdentifier']])

    def test_its_source_archive_says_which_code_it_is(self):
        sys.path.insert(0, str(PORTING))
        self.addCleanup(sys.path.remove, str(PORTING))
        from tools import game_code
        self.assertEqual({make_app.CODE_RECORD, code_updates.RECORD}, {game_code.FILE})
        said = {'schema': 1, 'commit': 'a' * 40, 'number': 7, 'games': {'oot': '1' * 16}}
        with tempfile.TemporaryDirectory() as root, mock.patch.object(make_app, 'build_python', lambda: sys.executable):
            repo = write(Path(root, 'repo'), {
                'build_app.py': '', 'tools/builder_jobs/__main__.py': '', 'tools/game_code.py': f'print({json.dumps(json.dumps(said))})\n',
                'games/totk/third_party/d2r_gfx/gfx/nvn/totk_seed_image.h': '', 'games/oot/ios/tools/seed_image.py': '',
                'games/totk/ios/tools/seed_image.py': ''})
            for git in (['init', '-q'], ['add', '.'], ['-c', 'user.name=T', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false',
                                                       'commit', '-qm', 'fixture']):
                subprocess.run(['git', '-C', str(repo), *git], check=True, capture_output=True)
            for prebuilt in (None, write(Path(root, 'prebuilt'), {'manifest.json': '{}'})):
                make_app.source_archive(repo, Path(root, 'source.tar.gz'), prebuilt=prebuilt)
                with tarfile.open(Path(root, 'source.tar.gz')) as tar:
                    self.assertEqual(json.load(tar.extractfile('.mng-code.json')), said)
                    self.assertEqual('.prebuilt/manifest.json' in tar.getnames(), prebuilt is not None)

    def test_the_record_of_this_repository(self):
        """The real tool on the real tree: a number that grows with every commit, and a code for every game."""
        with mock.patch.object(make_app, 'build_python', lambda: sys.executable):
            said = json.loads(make_app.code_record(PORTING, 'HEAD'))
        self.assertGreater(said['number'], 1)
        self.assertLessEqual({'oot', 'totk', 'botw'}, set(said['games']))


class Proxy(unittest.TestCase):
    """curl reads a proxy only from the environment, which an app opened from the Finder does not have."""
    def setUp(self):
        patch = mock.patch.dict(os.environ)
        patch.start()
        self.addCleanup(patch.stop)
        for name in ('https_proxy', 'HTTPS_PROXY', 'all_proxy', 'ALL_PROXY'):
            os.environ.pop(name, None)

    def used(self, url, proxies, bypass=False):
        request = releases.urllib.request
        with mock.patch.object(request, 'getproxies_macosx_sysconf', lambda: proxies), \
                mock.patch.object(request, 'proxy_bypass_macosx_sysconf', lambda host: bypass):
            cmd = releases.command(url)
        return cmd[cmd.index('--proxy') + 1] if '--proxy' in cmd else None

    def test_the_one_of_system_settings_is_used(self):
        url, proxy = 'https://github.com/x', 'http://127.0.0.1:7890'
        self.assertEqual(self.used(url, {'http': 'http://127.0.0.1:1', 'https': proxy}), proxy)
        self.assertEqual(self.used(url, {'socks': 'http://127.0.0.1:7891'}), 'socks5h://127.0.0.1:7891')
        self.assertIsNone(self.used(url, {}))
        self.assertIsNone(self.used(url, {'https': proxy}, bypass=True))
        self.assertIsNone(self.used('http://127.0.0.1:5/x', {'https': proxy}))   # the tests' server
        os.environ['https_proxy'] = 'http://127.0.0.1:1'
        self.assertIsNone(self.used(url, {'https': proxy}))   # curl takes that one itself

    def test_curl_goes_through_it(self):
        heard = []
        with socket.create_server(('127.0.0.1', 0)) as proxy:
            def answer():
                client, _ = proxy.accept()
                with client:
                    heard.append(client.recv(4096).split(b'\r\n')[0])
                    client.sendall(b'HTTP/1.1 502 no\r\nContent-Length: 0\r\n\r\n')
            thread = threading.Thread(target=answer, daemon=True)
            thread.start()
            with mock.patch.object(releases, 'system_proxy', lambda url: f'http://127.0.0.1:{proxy.getsockname()[1]}'):
                with self.assertRaises(releases.ReleaseError):
                    releases.curl('https://example.invalid/code.zip', connect=5)
            thread.join(10)
        self.assertEqual(heard, [b'CONNECT example.invalid:443 HTTP/1.1'])


if __name__ == '__main__':
    unittest.main()
