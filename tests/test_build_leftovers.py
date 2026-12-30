"""A build or update that finds what an earlier one left half-made goes on instead of stopping at it, on every try (the
website's build reports of 2026-12-16: 360, 363, 386, 390, 391, 401-403, 432)."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

import build_app  # noqa: E402
from tools import app_strays, work_env  # noqa: E402
from tools.port_app import adapter, bundle  # noqa: E402


def module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


class Temp(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)

    def broken_environment(self):
        """A work folder's venv made by a Launcher that was moved away since: its Python is a link to nothing."""
        (self.work / 'venv/bin').mkdir(parents=True)
        (self.work / 'venv/bin/python').symlink_to('/gone/bin/python3.14')


class Environment(Temp):
    def test_an_environment_whose_python_is_gone_is_made_again(self):
        self.broken_environment()
        calls = []
        with mock.patch.object(subprocess, 'run', side_effect=lambda cmd, **kw: calls.append(list(map(str, cmd)))):
            adapter.python_for(self.work, packages=('a==1',))
        self.assertEqual(calls[0][1:], ['-m', 'venv', '--clear', str(self.work / 'venv')])

    def test_venv_needs_the_clear_for_it(self):
        """What the fix relies on: without --clear Python's own venv keeps the dead link (and stops at it when it installs pip)."""
        make = [sys.executable, '-m', 'venv', '--without-pip']
        subprocess.run([*make, self.work / 'venv'], check=True)
        for link in (self.work / 'venv/bin').glob('*'):
            if link.is_symlink() and os.readlink(link).startswith('/'):
                link.unlink()
                link.symlink_to('/gone/bin/python3.14')
        subprocess.run([*make, self.work / 'venv'], capture_output=True)
        self.assertFalse((self.work / 'venv/bin/python').exists())
        subprocess.run([*make, '--clear', self.work / 'venv'], check=True)
        self.assertEqual(subprocess.run([self.work / 'venv/bin/python', '-c', '']).returncode, 0)

    def test_an_environment_without_pip_is_made_again(self):
        """Reports 2114 and 2115: the disk was full while the environment was made; every later build of that work folder
        ended at "No module named pip"."""
        venv = self.work / 'venv'
        self.assertFalse(work_env.usable(venv))
        subprocess.run([sys.executable, '-m', 'venv', '--without-pip', venv], check=True)
        self.assertTrue((venv / 'bin/python').exists())
        self.assertFalse(work_env.usable(venv))
        subprocess.run([sys.executable, '-m', 'venv', '--clear', venv], check=True)
        self.assertTrue(work_env.usable(venv))
        (venv / 'bin/python').unlink()
        self.assertFalse(work_env.usable(venv))

    def test_no_build_looks_at_the_python_alone(self):
        """A build with a record of its own beside the packages (.packages, requirements.txt) writes it last, and makes the
        environment again without it."""
        listed = subprocess.run(['git', 'ls-files', 'build_app.py', 'games/*.py', 'tools/port_app/*.py'], cwd=ROOT, capture_output=True,
                                text=True, check=True).stdout.split()
        asked = 0
        for name in listed:
            lines = (ROOT / name).read_text(errors='replace').splitlines() if '/tests/' not in name else []
            for n, line in enumerate(lines):
                if re.search(r"'-m', ?'venv'", line):
                    context = 20 if name == 'games/oot/build.py' else 4
                    near = '\n'.join(lines[max(0, n - context):n + context + 1])
                    self.assertTrue('work_env.usable(' in near or 'marker.is_file()' in near or 'made.is_file()' in near
                                    or 'stamp.is_file()' in near, f'{name}:{n + 1}')
                    asked += 'work_env.usable(' in near
        self.assertGreater(asked, 8)

    def test_every_build_makes_it_from_nothing(self):
        listed = subprocess.run(['git', 'ls-files', 'build_app.py', 'games/*.py'], cwd=ROOT, capture_output=True, text=True,
                                check=True).stdout.split()
        found = 0
        for name in listed:
            lines = (ROOT / name).read_text(errors='replace').splitlines() if '/tests/' not in name else []
            for n, line in enumerate(lines):
                if re.search(r"'-m', ?'venv'", line):
                    found += 1
                    self.assertTrue('--clear' in line or any('rmtree(' in before for before in lines[n - 2:n]), f'{name}:{n + 1}')
        self.assertGreater(found, 9)

    def test_an_update_of_ocarina_of_time_makes_the_one_it_lacks(self):
        oot = module(ROOT / 'games/oot/build.py', 'oot_build_leftovers')
        ran = []
        def check(cmd, **_):
            return types.SimpleNamespace(returncode=int(cmd[-1] == 'import lz4.block,capstone,zbic'))
        with mock.patch.object(oot.subprocess, 'run', side_effect=check):
            python = oot.tools_python(self.work, lambda cmd, step, cwd=None: ran.append((step, list(map(str, cmd)))))
        self.assertEqual(python, self.work / 'venv/bin/python')
        self.assertEqual([step for step, _ in ran], ['python-environment', 'python-dependencies'])
        self.assertIn('--clear', ran[0][1])
        source = (ROOT / 'games/oot/build.py').read_text()
        for entry in ('def shader_steps(', "print('code mods: '"):
            near = source[source.index(entry) - 60:source.index(entry) + 900]
            self.assertIn('tools_python(work,run)', near, entry)

    def test_an_older_ocarina_python_environment_is_rebuilt(self):
        oot = module(ROOT / 'games/oot/build.py', 'oot_build_old_python')
        python = self.work / 'venv/bin/python'
        python.parent.mkdir(parents=True)
        python.touch()
        rebuilt = False
        ran = []

        def run(cmd, step, cwd=None):
            nonlocal rebuilt
            ran.append((step, list(map(str, cmd))))
            rebuilt = True

        def check(cmd, **_):
            if str(cmd[0]) == str(python) and cmd[-1] == 'import compression.zstd':
                return types.SimpleNamespace(returncode=int(not rebuilt))
            return types.SimpleNamespace(returncode=0)

        with mock.patch.object(oot, 'build_helpers', return_value=types.SimpleNamespace(TOOL_PATHS=['/build-bin'])), \
                mock.patch.object(oot.shutil, 'which', return_value='/build-bin/python3.14'), \
                mock.patch.object(oot.subprocess, 'run', side_effect=check):
            self.assertEqual(oot.tools_python(self.work, run), python)
        self.assertEqual([step for step, _ in ran], ['python-environment'])
        self.assertIn('--clear', ran[0][1])
        self.assertEqual(ran[0][1][0], '/build-bin/python3.14')

    def test_ocarina_packaging_uses_the_work_python_for_game_resources(self):
        source = (ROOT / 'games/oot/build.py').read_text()
        package = source[source.index('def package_app('):source.index('\ndef ', source.index('def package_app(') + 1)]
        self.assertIn("py=work/'venv/bin/python'", package)
        for name in ('make_opening_overlay.py', 'make_vr_rig.py', 'make_vr_icons.py', 'make_place_names.py'):
            self.assertIn("[py,GAME/'scripts/" + name + "'", package)
        self.assertNotIn('sys.executable', package)


@unittest.skipUnless(sys.platform == 'darwin', 'codesign')
class FilesInTheApp(Temp):
    """Report 2110: somebody's file beside the app's Contents, copied by the update; codesign refused the new app at the
    last step, on every try."""
    def app(self, name):
        app = self.work / name
        (app / 'Contents/MacOS').mkdir(parents=True)
        shutil.copy('/usr/bin/true', app / 'Contents/MacOS/Game')
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': 'Game', 'CFBundleIdentifier': 'test.game'}))
        return app

    def signed(self, app):
        return subprocess.run(['codesign', '--force', '--sign', '-', app], capture_output=True, text=True)

    def test_they_go_beside_the_app_and_it_can_be_signed(self):
        app = self.app('Game.app')
        self.assertIsNone(app_strays.move_out(app))
        (app / '.DS_Store').write_text('')
        self.assertEqual(self.signed(app).returncode, 0)
        (app / 'notes.txt').write_text('mine')
        (app / 'mods').mkdir()
        self.assertIn('unsealed contents', self.signed(app).stderr)
        said = []
        folder = app_strays.move_out(app, said.append)
        self.assertEqual(sorted(os.listdir(folder)), ['mods', 'notes.txt'])
        self.assertEqual((folder / 'notes.txt').read_text(), 'mine')
        self.assertIn('mods, notes.txt', said[0])
        self.assertEqual(self.signed(app).returncode, 0)
        (app / 'notes.txt').write_text('another')
        self.assertNotEqual(app_strays.move_out(app, said.append), folder)
        self.assertEqual((folder / 'notes.txt').read_text(), 'mine')

    def test_no_install_deletes_them(self):
        for name, install in (('Zelda.app', lambda new, out: build_app.install_app(new, out, verify=lambda app: True, remove=shutil.rmtree)),
                              ('Port.app', lambda new, out: bundle.install_app(new, out, verify=lambda app: True, remove=shutil.rmtree))):
            with self.subTest(name), mock.patch.object(bundle, '_ask'), contextlib.redirect_stdout(io.StringIO()):
                out, new = self.app(name), self.app(name + '.new')
                (out / 'notes.txt').write_text('mine')
                install(new, out)
                self.assertEqual(sorted(os.listdir(out)), ['Contents'])
                self.assertEqual([p.read_text() for p in self.work.glob(f'{out.stem} - */notes.txt')], ['mine'])

    def test_an_install_that_fails_leaves_them_in_the_app(self):
        def refuse(*args):
            raise OSError('stopped')
        for name, install in (('Zelda.app', lambda new, out: build_app.install_app(new, out, verify=refuse, remove=shutil.rmtree)),
                              ('Port.app', lambda new, out: bundle.install_app(new, out, check=True, verify=refuse, remove=shutil.rmtree))):
            with self.subTest(name), contextlib.redirect_stdout(io.StringIO()):
                out, new = self.app(name), self.app(name + '.new')
                (out / 'notes.txt').write_text('mine')
                (out / 'mods').mkdir()
                (out / 'mods/a.txt').write_text('a mod')
                with self.assertRaises(OSError):
                    install(new, out)
                self.assertEqual(sorted(os.listdir(out)), ['Contents', 'mods', 'notes.txt'])
                self.assertEqual((out / 'mods/a.txt').read_text(), 'a mod')
                self.assertEqual(list(self.work.glob(f'{out.stem} - *')), [])

    def test_an_update_moves_them_before_it_copies_the_app(self):
        source = (ROOT / 'update_runtime.py').read_text()
        self.assertLess(source.index('app_strays.move_out(app)'), source.index('build_app.clone_app_except(app, tmp, skips)'))
        self.assertLess(source.index('app_strays.move_out(app)'), source.index('build_app.copy_tree(app, tmp)'))


class StoppedImport(Temp):
    def package(self):
        """The reader of a .nup with one ExeFS and one RomFS file, as import_nup.py reads it."""
        files = {1: b'the code', 2: b'the data' * 5}
        reader = mock.MagicMock()
        reader.__enter__.return_value = reader
        reader.files = {i: (0, len(d), hashlib.sha256(d).digest()) for i, d in files.items()}
        reader.read_file.side_effect = files.__getitem__
        reader.super = {'toc_sha256': b'\1' * 32}
        return reader

    def test_ocarina_of_time_writes_its_image_again(self):
        nup = module(ROOT / 'games/oot/scripts/import_nup.py', 'oot_import_nup_leftovers')
        (self.work / 'romfs').mkdir()
        (self.work / 'romfs/romfs.bin.partial').write_bytes(b'half an im')
        with mock.patch.object(nup, 'NupReader', return_value=self.package()), \
                mock.patch.object(nup, 'package_files', return_value=([('exefs/main', 1)], [('a.bin', 2)], [])), \
                contextlib.redirect_stdout(io.StringIO()):
            nup.import_package('game.nup', self.work)
        self.assertEqual((self.work / 'romfs/romfs.bin').read_bytes(), b'the data' * 5)
        self.assertEqual(json.loads((self.work / 'romfs/index.json').read_text())['romfs_size'], 40)
        self.assertFalse((self.work / 'romfs/romfs.bin.partial').exists())

    def import_once(self, nup):
        with mock.patch.object(nup, 'NupReader', return_value=self.package()), \
                mock.patch.object(nup, 'package_files', return_value=([('exefs/main', 1)], [('a.bin', 2)], [])), \
                contextlib.redirect_stdout(io.StringIO()) as out:
            result = nup.import_package('game.nup', self.work)
        return result, out.getvalue()

    def test_ocarina_of_time_takes_another_nup_in_the_same_work_folder(self):
        """Report 650 (2026-12-18): a player replaced a damaged .nup and the import refused the work folder for good
        ("existing RomFS has different provenance"). The other .nup's code, image and index give way to this one."""
        nup = module(ROOT / 'games/oot/scripts/import_nup.py', 'oot_import_nup_other')
        (self.work / 'romfs').mkdir()
        (self.work / 'exefs').mkdir()
        (self.work / 'exefs/main').write_bytes(b'other code')
        (self.work / 'romfs/romfs.bin').write_bytes(b'another image')
        (self.work / 'romfs/index.json').write_text(json.dumps(dict(source_identity=dict(toc_sha256='22' * 32, version=131072),
                                                                    romfs_size=13)))
        result, said = self.import_once(nup)
        self.assertIn('holds the import of another .nup', said)
        self.assertEqual((self.work / 'exefs/main').read_bytes(), b'the code')
        self.assertEqual((self.work / 'romfs/romfs.bin').read_bytes(), b'the data' * 5)
        self.assertEqual(result['source_identity'], dict(toc_sha256='01' * 32, version=131072))
        again, said = self.import_once(nup)   # the same .nup once more: reused, not written again
        self.assertIn('reusing the verified NUP RomFS', said)
        self.assertEqual(again['romfs_sha256'], result['romfs_sha256'])

    def test_ocarina_of_time_writes_a_lost_image_of_the_same_nup_again(self):
        nup = module(ROOT / 'games/oot/scripts/import_nup.py', 'oot_import_nup_lost')
        self.import_once(nup)
        (self.work / 'romfs/romfs.bin').unlink()
        result, said = self.import_once(nup)
        self.assertIn('missing or incomplete', said)
        self.assertEqual((self.work / 'romfs/romfs.bin').read_bytes(), b'the data' * 5)
        self.assertEqual(result['romfs_size'], 40)

    def test_the_code_of_a_stopped_import_goes_before_the_next(self):
        """games/*/scripts/import_dump.py refuses an exefs folder that exists."""
        for name, importer in (('build_app.py', "run([py, 'scripts/import_dump.py', dump, '--output', tree / f'extracted/{v}', '--update', g['update'],\n"),
                               ('games/oot/build.py', "run([py,'scripts/import_dump.py',source,'--output',extracted,'--update','131072'],")):
            source = (ROOT / name).read_text()
            self.assertEqual(source.count(importer), 1, name)
            self.assertIn('shutil.rmtree(exefs' if name == 'build_app.py' else "shutil.rmtree(extracted/'exefs'",
                          source[:source.index(importer)][-200:], name)


class Registration(Temp):
    def test_an_app_that_macos_does_not_register_now_is_built_all_the_same(self):
        for code in (0, 1):
            tool = self.work / f'lsregister-{code}'
            tool.write_text(f'#!/bin/sh\necho "told of $2"\nexit {code}\n')
            tool.chmod(0o755)
            out = io.StringIO()
            with mock.patch.object(build_app, 'LSREGISTER', str(tool)), contextlib.redirect_stdout(out):
                build_app.register_app(self.work / 'Game.app', self.work)
            self.assertEqual((self.work / 'register-app.log').read_text(), f'told of {self.work / "Game.app"}\n')
            self.assertEqual('did not register' in out.getvalue(), bool(code))

    def test_no_build_stops_at_it(self):
        listed = subprocess.run(['git', 'ls-files', '*.py'], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()
        for name in listed:
            if 'tests/' not in name and (ROOT / name).is_file():
                self.assertNotRegex((ROOT / name).read_text(errors='replace'), r'(?<![.\w])run\(\[(?:build_app\.)?LSREGISTER', name)


class MissingUpdate(Temp):
    def test_the_message_names_the_file_the_update_and_what_it_holds(self):
        title, game = next((t, g) for t, g in build_app.NS2.items() if g['version'] != 'fefw')
        exefs = self.work / 'dump/base/exefs'
        exefs.mkdir(parents=True)
        for held, words in ((None, 'no updates/'), ('65536', '65536')):
            if held:
                (self.work / 'dump/updates' / held).mkdir(parents=True)
            args = types.SimpleNamespace(game=self.work / 'dump', keys=None, platform='macos', install_mod_romfs=None, mod=None, update=None, dlc=None, out=None, work=None)
            with mock.patch.object(build_app, 'ns2_source_title', return_value=title), \
                    self.assertRaises(build_app.BuildError) as caught:
                self.build(args)
            self.assertIn(f'needs updates/{game["update"]}', str(caught.exception))
            self.assertTrue(str(caught.exception).endswith('this dump has ' + words), str(caught.exception))

    def build(self, args):
        return build_app.main_ns2(args, args.game)


if __name__ == '__main__':
    unittest.main()
