"""A game the release's programs do not cover (classify.PREBUILT_GAMES) compiles its runtime on the player's Mac, and
Metal 4 and MetalFX frame interpolation come with the macOS 26 SDK. 2026-12-14: a player's Mario Kart 8 Deluxe build
(Launcher 1.2.5, macOS 26.1) ran five steps, then stopped at "cannot find protocol declaration for 'MTL4CommandBuffer'"
with /Library/Developer/CommandLineTools/SDKs/MacOSX.sdk: nothing checked the SDK of such a game (checks.py skips the
developer tools when the source is compile_free, classify.plan asks for clang only). MNG Launcher's job
(tools/builder_jobs/build_job.py run) now checks it before the build starts: when the folder xcode-select names has an
older SDK and Xcode's or the command line tools' has 26, the build uses that one; when none has, it stops at once with
what to do."""
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build_app  # noqa: E402
from tools import macos_sdk  # noqa: E402
from tools.builder_jobs import build_job, checks, classify  # noqa: E402
from tools.builder_jobs.events import Emitter  # noqa: E402


def xcrun(versions, macosx=None, others=False, unreadable=(), headerless=()):
    """A subprocess.run for xcrun's SDK queries: versions maps the DEVELOPER_DIR it runs with (None: not set, the folder
    xcode-select names) to what a bare `xcrun --show-sdk-version` answers there; macosx to what `xcrun --sdk macosx`
    answers there, (version, path). Any other command fails the test, or answers 0 with others; the folders of the
    bare queries, in order, and every command with its environment."""
    calls, seen = [], []

    def run(cmd, **kw):
        folder = (kw.get('env') or {}).get('DEVELOPER_DIR')
        seen.append((cmd, kw.get('env')))
        out = None
        if cmd[:2] == ['xcrun', '--show-sdk-version']:
            calls.append(folder)
            out = versions.get(folder, '')
        elif cmd[:4] == ['xcrun', '--sdk', 'macosx', '--show-sdk-version']:
            out = (macosx or {}).get(folder, ('', ''))[0]
        elif cmd[:4] == ['xcrun', '--sdk', 'macosx', '--show-sdk-path']:
            out = (macosx or {}).get(folder, ('', ''))[1]
        elif cmd[:2] == ['xcrun', 'clang']:   # macos_sdk.links; unreadable: the folders whose linker is older than their SDK
            return subprocess.CompletedProcess(cmd, int(folder in unreadable), stdout='', stderr='ld: multiple errors: tapi error: malformed file\n/S/libobjc.A.tbd:4:54: error: unknown architecture' if folder in unreadable else '')
        elif cmd[:2] == ['xcrun', 'clang++']:   # macos_sdk.headers; headerless: the folders without the C++ library's headers
            return subprocess.CompletedProcess(cmd, int(folder in headerless), stdout='', stderr="<stdin>:1:10: fatal error: 'string' file not found" if folder in headerless else '')
        elif not others:
            raise AssertionError(f'unexpected command {cmd}')
        if out is None:
            return subprocess.CompletedProcess(cmd, 0, stdout='' if kw.get('text') else b'', stderr='')
        return subprocess.CompletedProcess(cmd, 0 if out else 1, stdout=out + '\n' if out else '', stderr='')
    run.seen = seen
    return run, calls


class BuildSdk(unittest.TestCase):
    def setUp(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        self.xcode, self.clt = tmp / 'Xcode.app/Contents/Developer', tmp / 'CommandLineTools'
        for folder in (self.xcode, self.clt):
            (folder / 'usr/bin').mkdir(parents=True)
        patcher = mock.patch.object(macos_sdk, 'DEVELOPER_FOLDERS', (self.xcode, self.clt))
        patcher.start()
        self.addCleanup(patcher.stop)

    def sdk(self, versions, env=None, macosx=None, unreadable=(), headerless=()):
        run, calls = xcrun(versions, macosx, unreadable=unreadable, headerless=headerless)
        with mock.patch.object(checks.subprocess, 'run', side_effect=run):
            return checks.build_sdk(env or {}), calls

    def test_the_selected_folders_sdk_26_builds_as_it_is(self):
        self.assertEqual(self.sdk({None: '26.1'}), (({}, None), [None]))

    def test_an_older_selected_sdk_builds_with_xcodes(self):
        (changes, problem), _ = self.sdk({None: '15.5', str(self.xcode): '26.2'})
        self.assertEqual((changes, problem), ({'DEVELOPER_DIR': str(self.xcode)}, None))

    def test_an_older_xcode_selected_builds_with_the_command_line_tools(self):
        (changes, problem), _ = self.sdk({None: '16.4', str(self.xcode): '16.4', str(self.clt): '26.1'})
        self.assertEqual((changes, problem), ({'DEVELOPER_DIR': str(self.clt)}, None))

    def test_a_folder_that_is_not_there_is_not_asked(self):
        shutil.rmtree(self.xcode)
        (changes, _), calls = self.sdk({None: '15.5', str(self.clt): '26.0'})
        self.assertEqual((changes, calls), ({'DEVELOPER_DIR': str(self.clt)}, [None, str(self.clt)]))

    def test_a_linker_older_than_its_sdk_is_not_built_with(self):
        """Report 1999 (2026-12-27): SDK 27.3 beside older tools; the build stopped at its link, ten minutes in."""
        (changes, problem), _ = self.sdk({None: '27.3', str(self.clt): '27.3'}, unreadable=(None,))
        self.assertEqual((changes, problem), ({'DEVELOPER_DIR': str(self.clt)}, None))
        (changes, problem), _ = self.sdk({None: '27.3', str(self.clt): '27.3'}, unreadable=(None, str(self.clt)))
        self.assertEqual(changes, {})
        self.assertIn('27.3', problem)
        self.assertNotIn('no Metal 4', problem)

    def test_tools_without_the_cxx_headers_are_not_built_with(self):
        """Report 2426 (Persona 5 Royal, 2027-01-01): "'string' file not found" in the middle of the build. Only the Zelda
        games' build asked for these headers first (#41)."""
        (changes, problem), _ = self.sdk({None: '26.2', str(self.clt): '26.2'}, headerless=(None,))
        self.assertEqual((changes, problem), ({'DEVELOPER_DIR': str(self.clt)}, None))
        (changes, problem), _ = self.sdk({None: '26.2', str(self.clt): '26.2'}, headerless=(None, str(self.clt)))
        self.assertEqual(changes, {})
        self.assertIn('C++', problem)
        self.assertNotIn('no Metal 4', problem)
        self.assertIn('xcode-select --install', problem)

    def test_no_folder_with_26_stops_with_what_to_do(self):
        (changes, problem), _ = self.sdk({None: '15.5', str(self.xcode): '15.5', str(self.clt): '15.5'})
        self.assertEqual(changes, {})
        for words in ('15.5', 'Metal 4', 'xcode-select --install', 'Xcode 26'):
            self.assertIn(words, problem)

    def test_a_folder_xcrun_says_nothing_of_is_not_26(self):
        (changes, problem), _ = self.sdk({})
        self.assertEqual(changes, {})
        self.assertIn('Metal 4', problem)

    def test_a_bare_xcrun_that_names_no_sdk_builds_with_the_macosx_sdk_as_sdkroot(self):
        """PR #2555: with Xcode and the command line tools both installed, a bare `xcrun --show-sdk-version` can answer
        nothing while `xcrun --sdk macosx` names the SDK; the build compiles with a bare `xcrun clang`, so it gets that
        SDK as SDKROOT."""
        sdk = '/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX26.2.sdk'
        (changes, problem), _ = self.sdk({}, macosx={None: ('26.2', sdk)})
        self.assertEqual((changes, problem), ({'SDKROOT': sdk}, None))


class Job(unittest.TestCase):
    def test_which_jobs_compile_on_this_mac(self):
        cases = [({}, 'full', 'mk8dx', True), ({}, 'express', 'odyssey', True), ({}, 'fast', 'acnh', True),
                 ({}, 'full', 'totk', False), ({}, 'express', 'oot', False), ({'platform': 'ios'}, 'full', 'mk8dx', False),
                 ({}, 'shaders', 'mk8dx', False), ({}, 'mod-install', 'oot', False), ({}, 'full', None, False)]
        for request, kind, game, compiles in cases:
            self.assertEqual(build_job.compiles_here(request, kind, game), compiles, (request, kind, game))
        self.assertTrue(classify.PREBUILT_GAMES >= {'totk', 'botw', 'oot'})

    def test_a_ports_build_is_refused_before_anything_starts(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        command = (tmp / 'build.py', [], tmp / 'work', tmp / 'A.app', 'full', 'mk8dx')
        with mock.patch.object(build_job, 'command', return_value=command), \
                mock.patch.object(classify, 'no_developer_tools', return_value=False), \
                mock.patch.object(checks, 'build_sdk', return_value=({}, 'the macOS 15.5 SDK has no Metal 4')), \
                mock.patch.object(build_job.subprocess, 'Popen', side_effect=AssertionError('the build started')):
            with self.assertRaisesRegex(build_job.Refused, '15.5 SDK has no Metal 4'):
                build_job.run({}, Emitter(io.StringIO()), tmp / 'history')

    def test_the_other_folder_goes_to_the_build_and_its_log(self):
        out = io.StringIO()
        with mock.patch.object(classify, 'no_developer_tools', return_value=False), \
                mock.patch.object(checks, 'build_sdk', return_value=({'DEVELOPER_DIR': '/Applications/Xcode.app/Contents/Developer'}, None)):
            env = build_job.with_build_sdk({'PATH': '/usr/bin'}, 'mk8dx', Emitter(out))
        self.assertEqual(env, {'PATH': '/usr/bin', 'DEVELOPER_DIR': '/Applications/Xcode.app/Contents/Developer'})
        self.assertIn('/Applications/Xcode.app/Contents/Developer', out.getvalue())

    def test_without_developer_tools_it_says_to_install_them(self):
        with mock.patch.object(classify, 'no_developer_tools', return_value=True), \
                mock.patch.object(checks, 'build_sdk', side_effect=AssertionError('xcrun opens the install dialog')):
            with self.assertRaisesRegex(build_job.Refused, 'xcode-select --install'):
                build_job.with_build_sdk({}, 'mk8dx', Emitter(io.StringIO()))


class OneAnswer(unittest.TestCase):
    """The Launcher's check page, its build job and build_app ask one function (tools/macos_sdk.py): on one Mac they
    take the same SDK. Before 2026-12-14 each had its own xcrun queries: the build job tried Xcode's folder, the check
    page and build_app did not, and only these two asked `xcrun --sdk macosx` (PR #2555)."""

    def setUp(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        self.xcode, self.clt = tmp / 'Xcode.app/Contents/Developer', tmp / 'CommandLineTools'
        for folder in (self.xcode, self.clt):
            (folder / 'usr/bin').mkdir(parents=True)
        for patcher in (mock.patch.object(macos_sdk, 'DEVELOPER_FOLDERS', (self.xcode, self.clt)),
                        mock.patch.dict(os.environ, {k: v for k, v in os.environ.items()
                                                     if k not in ('SDKROOT', 'DEVELOPER_DIR')}, clear=True)):
            patcher.start()
            self.addCleanup(patcher.stop)

    def page(self, run):
        with mock.patch.object(checks, 'compile_free', return_value=False), \
                mock.patch.object(checks.subprocess, 'run', side_effect=run):
            return next(c for c in checks.checks(tempfile.gettempdir()) if c['id'] == 'sdk')

    def build(self, run, platform='macos'):
        with mock.patch.object(build_app, 'compile_free', return_value=False), \
                mock.patch.object(build_app.subprocess, 'run', side_effect=run), \
                mock.patch.object(build_app.shutil, 'which', return_value='/usr/bin/x'), \
                mock.patch.object(build_app, 'codec_libraries'):
            build_app.prerequisites(mock.Mock(platform=platform))
            return {k: os.environ.get(k) for k in ('SDKROOT', 'DEVELOPER_DIR') if os.environ.get(k)}

    def test_an_older_selected_sdk_takes_xcodes_everywhere(self):
        run, _ = xcrun({None: '15.5', str(self.xcode): '26.2'}, others=True)
        page = self.page(run)
        self.assertTrue(page['ok'])
        self.assertIn(f'26.2, DEVELOPER_DIR={self.xcode}', page['text'])
        clangxx = [env for cmd, env in run.seen if cmd[:2] == ['xcrun', 'clang++']]
        self.assertEqual(clangxx[0]['DEVELOPER_DIR'], str(self.xcode))
        with mock.patch.object(checks.subprocess, 'run', side_effect=run):
            self.assertEqual(checks.build_sdk({}), ({'DEVELOPER_DIR': str(self.xcode)}, None))
        self.assertEqual(self.build(run), {'DEVELOPER_DIR': str(self.xcode)})

    def test_a_build_for_iphone_keeps_the_selected_folder(self):
        """xcode-select's folder has the iOS SDK an iPhone or iPad build needs: it is not switched, and an older macOS
        SDK there stops that build."""
        run, _ = xcrun({None: '15.5', str(self.xcode): '26.2'}, others=True)
        with self.assertRaisesRegex(build_app.BuildError, '15.5 SDK'):
            self.build(run, 'ios')
        self.assertNotIn('DEVELOPER_DIR', os.environ)

    def test_a_bare_xcrun_that_names_no_sdk_takes_the_macosx_sdk_everywhere(self):
        sdk = '/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX26.2.sdk'
        run, _ = xcrun({}, macosx={None: ('26.2', sdk)}, others=True)
        self.assertIn(f'26.2, SDKROOT={sdk}', self.page(run)['text'])
        with mock.patch.object(checks.subprocess, 'run', side_effect=run):
            self.assertEqual(checks.build_sdk({}), ({'SDKROOT': sdk}, None))
        self.assertEqual(self.build(run), {'SDKROOT': sdk})

    def test_no_sdk_26_anywhere_is_refused_everywhere(self):
        run, _ = xcrun({None: '15.5', str(self.xcode): '15.5', str(self.clt): '16.4'}, others=True)
        self.assertFalse(self.page(run)['ok'])
        with mock.patch.object(checks.subprocess, 'run', side_effect=run):
            self.assertIn('15.5', checks.build_sdk({})[1])
        with self.assertRaisesRegex(build_app.BuildError, '15.5 SDK'):
            self.build(run)


if __name__ == '__main__':
    unittest.main()
