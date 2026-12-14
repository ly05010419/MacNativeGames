"""A game the release's programs do not cover (classify.PREBUILT_GAMES) compiles its runtime on the player's Mac, and
Metal 4 and MetalFX frame interpolation come with the macOS 26 SDK. 2026-12-14: a player's Mario Kart 8 Deluxe build
(Launcher 1.2.5, macOS 26.1) ran five steps, then stopped at "cannot find protocol declaration for 'MTL4CommandBuffer'"
with /Library/Developer/CommandLineTools/SDKs/MacOSX.sdk: nothing checked the SDK of such a game (checks.py skips the
developer tools when the source is compile_free, classify.plan asks for clang only). MNG Launcher's job
(tools/builder_jobs/build_job.py run) now checks it before the build starts: when the folder xcode-select names has an
older SDK and Xcode's or the command line tools' has 26, the build uses that one; when none has, it stops at once with
what to do."""
import io
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.builder_jobs import build_job, checks, classify  # noqa: E402
from tools.builder_jobs.events import Emitter  # noqa: E402


def xcrun(versions):
    """A subprocess.run for `xcrun --show-sdk-version`: versions maps the DEVELOPER_DIR it runs with (None: not set,
    the folder xcode-select names) to that folder's SDK version; the folders it was run with, in order."""
    calls = []

    def run(cmd, **kw):
        if cmd[:2] != ['xcrun', '--show-sdk-version']:
            raise AssertionError(f'unexpected command {cmd}')
        folder = (kw.get('env') or {}).get('DEVELOPER_DIR')
        calls.append(folder)
        version = versions.get(folder, '')
        return subprocess.CompletedProcess(cmd, 0 if version else 1, stdout=version + '\n' if version else '', stderr='')
    return run, calls


class BuildSdk(unittest.TestCase):
    def setUp(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        self.xcode, self.clt = tmp / 'Xcode.app/Contents/Developer', tmp / 'CommandLineTools'
        for folder in (self.xcode, self.clt):
            (folder / 'usr/bin').mkdir(parents=True)
        patcher = mock.patch.object(checks, 'DEVELOPER_FOLDERS', (self.xcode, self.clt))
        patcher.start()
        self.addCleanup(patcher.stop)

    def sdk(self, versions, env=None):
        run, calls = xcrun(versions)
        with mock.patch.object(checks.subprocess, 'run', side_effect=run):
            return checks.build_sdk(env or {}), calls

    def test_the_selected_folders_sdk_26_builds_as_it_is(self):
        self.assertEqual(self.sdk({None: '26.1'}), ((None, None), [None]))

    def test_an_older_selected_sdk_builds_with_xcodes(self):
        (folder, problem), _ = self.sdk({None: '15.5', str(self.xcode): '26.2'})
        self.assertEqual((folder, problem), (str(self.xcode), None))

    def test_an_older_xcode_selected_builds_with_the_command_line_tools(self):
        (folder, problem), _ = self.sdk({None: '16.4', str(self.xcode): '16.4', str(self.clt): '26.1'})
        self.assertEqual((folder, problem), (str(self.clt), None))

    def test_a_folder_that_is_not_there_is_not_asked(self):
        shutil.rmtree(self.xcode)
        (folder, _), calls = self.sdk({None: '15.5', str(self.clt): '26.0'})
        self.assertEqual((folder, calls), (str(self.clt), [None, str(self.clt)]))

    def test_no_folder_with_26_stops_with_what_to_do(self):
        (folder, problem), _ = self.sdk({None: '15.5', str(self.xcode): '15.5', str(self.clt): '15.5'})
        self.assertIsNone(folder)
        for words in ('15.5', 'Metal 4', 'xcode-select --install', 'Xcode 26'):
            self.assertIn(words, problem)

    def test_a_folder_xcrun_says_nothing_of_is_not_26(self):
        (folder, problem), _ = self.sdk({})
        self.assertIsNone(folder)
        self.assertIn('Metal 4', problem)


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
                mock.patch.object(checks, 'build_sdk', return_value=(None, 'the macOS 15.5 SDK has no Metal 4')), \
                mock.patch.object(build_job.subprocess, 'Popen', side_effect=AssertionError('the build started')):
            with self.assertRaisesRegex(build_job.Refused, '15.5 SDK has no Metal 4'):
                build_job.run({}, Emitter(io.StringIO()), tmp / 'history')

    def test_the_other_folder_goes_to_the_build_and_its_log(self):
        out = io.StringIO()
        with mock.patch.object(classify, 'no_developer_tools', return_value=False), \
                mock.patch.object(checks, 'build_sdk', return_value=('/Applications/Xcode.app/Contents/Developer', None)):
            env = build_job.with_build_sdk({'PATH': '/usr/bin'}, 'mk8dx', Emitter(out))
        self.assertEqual(env, {'PATH': '/usr/bin', 'DEVELOPER_DIR': '/Applications/Xcode.app/Contents/Developer'})
        self.assertIn('/Applications/Xcode.app/Contents/Developer', out.getvalue())

    def test_without_developer_tools_it_says_to_install_them(self):
        with mock.patch.object(classify, 'no_developer_tools', return_value=True), \
                mock.patch.object(checks, 'build_sdk', side_effect=AssertionError('xcrun opens the install dialog')):
            with self.assertRaisesRegex(build_job.Refused, 'xcode-select --install'):
                build_job.with_build_sdk({}, 'mk8dx', Emitter(io.StringIO()))


if __name__ == '__main__':
    unittest.main()
