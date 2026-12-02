"""A released Launcher carries everything a build downloads (user 2026-11-20: "launcher 的目标 用户安装就能用 不需要 联网，
所有东西 我们打包的时候 都放进去"; most players are in China, where GitHub is blocked): Resources/offline.tar, made by the
porting repository's tools/deps/offline_pack.py and carried only when its check passed with the network off
(make_app.py offline_store), unpacked once by bundled_job.py prepare_offline and named to every job that would
download in MNG_OFFLINE_STORE (the porting code's tools/deps/offline.py then sends pip and git there; no .NET SDK
is carried, user 2026-11-21 "去掉 .net sdk")."""
import hashlib
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import sys
import tarfile
import tempfile
import unittest

from _repos import MAC, LREPO

sys.path.insert(0, str(MAC))
import bundled_job  # noqa: E402


def store_tar(files):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode='w') as t:
        for name, data in files.items():
            member = tarfile.TarInfo(f'offline/{name}')
            member.size = len(data)
            t.addfile(member, io.BytesIO(data))
    return buf.getvalue()


class PrepareOffline(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.resources = self.tmp / 'MNG Launcher.app/Contents/Resources'
        self.resources.mkdir(parents=True)
        self.support = self.tmp / 'support'

    def carry(self, data, digest=None):
        (self.resources / 'offline.tar').write_bytes(data)
        info = {'MNGOfflineStoreSHA256': digest or hashlib.sha256(data).hexdigest()}
        (self.resources.parent / 'Info.plist').write_bytes(plistlib.dumps(info))
        return info['MNGOfflineStoreSHA256']

    def test_unpacked_once_and_an_older_store_removed(self):
        old = self.support / 'offline' / ('0' * 64)
        old.mkdir(parents=True)
        digest = self.carry(store_tar({'manifest.json': b'{}', 'files/x': b'x'}))
        store = bundled_job.prepare_offline(self.resources, self.support)
        self.assertEqual(store, self.support / 'offline' / digest)
        self.assertEqual((store / 'files/x').read_bytes(), b'x')
        self.assertTrue((store / '.ready').is_file())
        self.assertFalse(old.exists())
        (store / 'files/x').write_bytes(b'kept')   # a second job does not unpack again
        self.assertEqual(bundled_job.prepare_offline(self.resources, self.support), store)
        self.assertEqual((store / 'files/x').read_bytes(), b'kept')

    def test_a_damaged_store_is_refused(self):
        self.carry(store_tar({'manifest.json': b'{}'}), digest='1' * 64)
        with self.assertRaisesRegex(ValueError, 'damaged'):
            bundled_job.prepare_offline(self.resources, self.support)

    def test_a_store_without_its_manifest_is_refused(self):
        self.carry(store_tar({'files/x': b'x'}))
        with self.assertRaisesRegex(ValueError, 'incomplete'):
            bundled_job.prepare_offline(self.resources, self.support)

    def test_a_launcher_without_a_store_downloads_as_before(self):
        (self.resources.parent / 'Info.plist').write_bytes(plistlib.dumps({}))
        self.assertIsNone(bundled_job.prepare_offline(self.resources, self.support))

    def test_every_job_that_would_download_is_given_the_store(self):
        self.assertEqual(set(bundled_job.OFFLINE_JOBS), {'build', 'tab', 'shaders', 'checks'})
        source = (MAC / 'bundled_job.py').read_text()
        self.assertIn("os.environ['MNG_OFFLINE_STORE'] = str(store)", source)


class ReleaseCarriesACheckedStore(unittest.TestCase):
    def test_a_release_makes_the_store_and_needs_its_offline_check(self):
        source = (MAC / 'make_app.py').read_text()
        self.assertIn("plist['MNGOfflineStoreSHA256'] = offline_store(REPO, store, ", source)
        self.assertIn("ap.add_argument('--offline-store', type=Path, default=CACHE / 'offline-store'", source)
        self.assertIn('if not checked(store):', source)
        self.assertIn("'Contents/Resources/offline.tar')", source)
        # the retired storage guard is no part of a release (user 2026-11-25): no command of it is named or run
        self.assertNotIn('storage_guard.py', source)

    def test_a_release_runs_the_check_itself_and_stops_when_it_did_not_pass(self):
        """The check denies the network itself (the porting repository's tests/test_offline_check_network.py), so the
        release runs it instead of asking a person to; a store that still has no record of passing stops the release."""
        import make_app
        from unittest import mock
        from _repos import PORTING
        store = Path(tempfile.mkdtemp()) / 'offline-store'
        self.addCleanup(shutil.rmtree, store.parent, True)
        ran = []
        with mock.patch.object(make_app, 'run', side_effect=lambda command, **kw: ran.append([str(c) for c in command])), \
             mock.patch.object(make_app, 'build_python', return_value='/the/launcher/python3.14'):
            with self.assertRaises(SystemExit) as stopped:
                make_app.offline_store(PORTING, store, store.parent / 'offline.tar')
        self.assertFalse((store.parent / 'offline.tar').exists(), 'a store that did not pass was packed')
        self.assertEqual(ran, [['/the/launcher/python3.14', '-B', '-m', 'tools.deps.offline_pack', 'build', str(store)],
                               ['/the/launcher/python3.14', '-B', '-m', 'tools.deps.offline_pack', 'check', str(store)]])
        self.assertIn('has not passed its check', str(stopped.exception))
        self.assertNotIn('storage_guard', str(stopped.exception))


class SmallerRelease(unittest.TestCase):
    """User 2026-11-22: "123 做": the release carries its games' source alone and a Python without what it never uses."""
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        import make_app
        self.make_app = make_app

    def test_the_python_loses_only_what_it_never_uses(self):
        python = self.tmp / 'python'
        for name in self.make_app.PYTHON_UNUSED:
            path = python / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if name.endswith(('.dylib', '.so')):
                path.write_bytes(b'x')
            else:
                path.mkdir()
        (python / 'lib/python3.14/ensurepip').mkdir(parents=True)
        ran = []
        from unittest import mock
        with mock.patch.object(self.make_app, 'run', side_effect=lambda cmd, **kw: ran.append([str(c) for c in cmd])):
            self.make_app.trim_python(python)
        self.assertFalse(any((python / name).exists() for name in self.make_app.PYTHON_UNUSED))
        self.assertTrue((python / 'lib/python3.14/ensurepip').is_dir())   # a build's venv needs it
        self.assertTrue(any('venv' in c for c in ran) and any('pip' in c for c in ran))
        with self.assertRaises(SystemExit):   # a Python that changed its layout is noticed, not half trimmed
            self.make_app.trim_python(python)
        for kept in ('ssl', 'ctypes', 'ensurepip', 'cryptography'):
            self.assertIn(kept, ' '.join(ran[0]))

    def test_the_source_is_what_the_porting_repository_names(self):
        import subprocess
        repo = self.tmp / 'repo'
        (repo / 'tools').mkdir(parents=True)
        (repo / 'games/kept').mkdir(parents=True)
        (repo / 'games/other').mkdir(parents=True)
        (repo / 'games/kept/a.txt').write_text('a')
        (repo / 'games/other/b.txt').write_text('b')
        (repo / 'tools/launcher_source.py').write_text(
            "import sys\nprint('.')\nprint(':(exclude)games/other')\n")
        git = lambda *a: subprocess.run(['git', '-C', str(repo), *a], check=True, capture_output=True)
        git('init', '-q')
        git('add', '.')
        git('-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '-q', '-m', 'x')
        archive = self.tmp / 'source.tar.gz'
        from unittest import mock
        with mock.patch.object(self.make_app, 'check_release_source'):
            self.make_app.source_archive(repo, archive)
        with tarfile.open(archive) as t:
            names = t.getnames()
        self.assertIn('games/kept/a.txt', names)
        self.assertNotIn('games/other/b.txt', names)


class AddOn(unittest.TestCase):
    """make_app.py --add-on: a folder of Swift files and addon.py (CoverAddOn.swift) built with the window's sources in a
    copy of the package, never in this checkout; its resources() puts what it carries in the app. The official release's
    3D is such a folder, kept private (user 2026-12-01: "开源不能有代码")."""
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        import make_app
        self.make_app = make_app

    def add_on(self, name='addon', swift=('CoverAddOns.swift', 'Extra.swift')):
        folder = self.tmp / name
        (folder / 'Sources').mkdir(parents=True)
        for f in swift:
            (folder / 'Sources' / f).write_text(f'// {f}\n')
        (folder / 'addon.py').write_text(
            'def resources(resources, required, say):\n'
            '    (resources / "AddOn").mkdir(parents=True)\n'
            '    (resources / "AddOn/required").write_text(str(required))\n'
            '    return ["thing"]\n')
        return folder

    def test_the_add_on_is_built_in_a_copy_of_the_package(self):
        folder = self.add_on()
        stage = self.make_app.package(self.tmp / 'swift', folder)
        self.assertNotEqual(stage, MAC)
        built = stage / 'Sources/MNGBuilder'
        self.assertEqual((built / 'CoverAddOns.swift').read_text(), '// CoverAddOns.swift\n')   # in our file's place
        self.assertTrue((built / 'Extra.swift').is_file())
        self.assertTrue((built / 'HomePage.swift').is_file())
        self.assertFalse((MAC / 'Sources/MNGBuilder/Extra.swift').exists())   # this checkout never holds it
        self.assertIn('let coverAddOn: (any CoverAddOn)? = nil', (MAC / 'Sources/MNGBuilder/CoverAddOns.swift').read_text())
        self.assertEqual(self.make_app.package(self.tmp / 'swift', None), MAC.resolve())

    def test_a_folder_that_is_not_an_add_on_stops(self):
        with self.assertRaises(SystemExit):   # no CoverAddOns.swift
            self.make_app.add_on_sources(self.add_on('a', swift=('Extra.swift',)))
        with self.assertRaises(SystemExit):   # would replace one of the window's own files
            self.make_app.add_on_sources(self.add_on('b', swift=('CoverAddOns.swift', 'HomePage.swift')))

    def test_its_resources_go_in_the_app(self):
        resources = self.tmp / 'Resources'
        self.assertEqual(self.make_app.add_on_resources(self.add_on(), resources, True), ['thing'])
        self.assertEqual((resources / 'AddOn/required').read_text(), 'True')

    def test_main_takes_the_add_on_and_says_so(self):
        source = (MAC / 'make_app.py').read_text()
        self.assertIn("exe = binary(a.scratch.expanduser(), add_on)", source)
        self.assertIn("carried = add_on_resources(add_on, stage / 'Contents/Resources', required=a.portable)", source)
        self.assertIn("plist['MNGAddOnCommit'] = addon_commit", source)


if __name__ == '__main__':
    unittest.main()
