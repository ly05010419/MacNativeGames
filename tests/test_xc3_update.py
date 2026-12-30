"""Xenoblade Chronicles 3's express update (games/xc3/build.py blocker / update), without game files: the installed app made
again from its work folder, with the version it says it is and the add-ons it carries (tests/port_update_cases.py). Every
tool of the build is a stand-in; codesign and the packing are real."""
import contextlib
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import plistlib
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from port_update_cases import UpdateCases, update_runtime  # noqa: E402

MODULES = ('sdk', 'subsdk0', 'main')
CARRIED = 'Contents/Resources/game/extracted'   # where make app puts the data


def digest(data):
    return hashlib.sha256(data).hexdigest()


@unittest.skipUnless(sys.platform == 'darwin', 'codesign')
class Update(UpdateCases, unittest.TestCase):
    GAME, VERSION = 'xc3', 'v720896'
    STEPS = ('pip', 'shader-tools', 'shader-prepare', 'shader-seed', 'shader-libs', 'prepare', 'app')
    IMAGE = 'extracted/v221/romfs/romfs.bin'
    PINNED = ('extracted/v221/exefs/main', IMAGE, 'extracted/v221/romfs/index.json', 'extracted/aoc/1/index.json')
    NEEDED = ('extracted/v221/exefs/subsdk0', 'extracted/v221/extraction-manifest.json', *PINNED)
    REWRITTEN = 'rewritten/v221/main.patched.bin'
    REWRITE, BEFORE = 'rewrite-main', 1
    FAILED = r'(?m)^ERROR: make failed'

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        spec = importlib.util.spec_from_file_location('xc3_update_build', ROOT / 'games/xc3/build.py')
        self.build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.build)
        self.game, self.update, self.dlc = (self.tmp / f'{name}.nsp' for name in ('base', 'update', 'dlc'))
        self.keys = self.tmp / 'the keys'
        for path in self.game_files():
            path.write_bytes(b'PFS0' + path.name.encode())
        self.work, self.out = self.tmp / 'work', self.tmp / 'apps/Xenoblade Chronicles 3.app'
        self.calls, self.failing = [], None
        self.pins = {folder: {'display_version': shown,
                              'exefs_sha256': {n: digest(self.code(folder, n)) for n in ('main', 'main.npdm', 'rtld', *MODULES)},
                              'rewritten_sha256': {f'{n}.patched.bin': digest(self.code(folder, n, 'rewritten')) for n in MODULES},
                              'romfs': {'size': len(self.image(folder)), 'sha256': digest(self.image(folder))}}
                     for folder, shown in (('v100', '1.0.0'), ('v221', '2.2.1'))}
        for name, value in (('expected', self.pins.__getitem__), ('run', self.run_tool), ('prerequisites', lambda: None),
                            ('check_package', lambda path, want: 1 if want == 'dlc' else None),
                            ('DATA', self.tmp / 'no mods')):
            patcher = mock.patch.object(self.build, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        patcher = mock.patch.object(self.build.bundle, 'register')
        patcher.start()
        self.addCleanup(patcher.stop)

    @staticmethod
    def code(folder, name, what='code'):
        return f'{what} {folder} {name}'.encode()

    @staticmethod
    def image(folder):
        return f'RomFS {folder}'.encode()

    @staticmethod
    def write(path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else json.dumps(data).encode())

    def run_tool(self, cmd, log, cwd=None, env=None):
        """The build's run(): what each tool leaves in the work folder, by the name of its log."""
        words, name = [str(c) for c in cmd], Path(log).stem
        self.calls.append((name, words))
        if name == self.failing:
            raise self.build.BuildError(f'{Path(words[0]).name} failed (exit 2); full output: {log}\nthe tool said why', log=log)
        made = dict(word.split('=', 1) for word in words if '=' in word)
        if name == 'venv':
            self.write(self.work / 'venv/bin/python', b'python')
            self.write(self.work / 'venv/lib/python3.14/site-packages/pip/__main__.py', b'')   # tools/work_env.py
        elif name == 'extract-code':
            folder = 'v221' if words[2] == str(self.update) else 'v100'
            for file in self.pins[folder]['exefs_sha256']:
                self.write(self.work / f'extracted/{folder}/exefs/{file}', self.code(folder, file))
            self.write(self.work / f'extracted/{folder}/extraction-manifest.json',
                       {'source': words[2], 'source_size': Path(words[2]).stat().st_size})
        elif name.startswith('rewrite-'):
            self.write(Path(words[3]) / f'{words[4]}.patched.bin', self.code(Path(words[3]).name, words[4], 'rewritten'))
        elif name == 'romfs':
            folder = 'v221' if str(self.update) in words else 'v100'
            image = self.image(folder)
            self.write(self.work / f'extracted/{folder}/romfs/romfs.bin', image)
            self.write(self.work / f'extracted/{folder}/romfs/index.json',
                       {'status': 'pass', 'romfs_sha256': digest(image), 'romfs_size': len(image)})
        elif name == 'aoc-1':
            self.write(self.work / 'extracted/aoc/1/index.json', {'status': 'pass', 'source': words[2]})
        elif name == 'app':
            self.make_app(Path(made['APP']), made['VERSION'])

    def make_app(self, app, folder):
        """make app: the program, the data of this version and, with 2.2.1, the add-ons."""
        program = app / 'Contents/MacOS/Xenoblade Chronicles 3'
        program.parent.mkdir(parents=True)
        shutil.copyfile('/usr/bin/true', program)
        program.chmod(0o755)
        shutil.copytree(self.work / f'extracted/{folder}/romfs', app / f'{CARRIED}/{folder}/romfs')
        if folder == 'v221' and (self.work / 'extracted/aoc').is_dir():
            shutil.copytree(self.work / 'extracted/aoc', app / f'{CARRIED}/aoc')
        self.write(app / 'Contents/Info.plist', plistlib.dumps({
            'CFBundleExecutable': program.name, 'CFBundleIdentifier': 'org.macnativegames.xc3', 'CFBundlePackageType': 'APPL',
            'CFBundleShortVersionString': self.pins[folder]['display_version']}))

    # --- UpdateCases' hooks -----------------------------------------------------------------------------------------------

    def game_files(self):
        return self.game, self.update, self.keys, self.dlc

    def full_build(self, *extra, base_only=False):
        given = () if base_only else ('--update', self.update, '--dlc', self.dlc)
        return self.said(lambda: self.build.main(
            [str(a) for a in (self.game, '-k', self.keys, *given, '--work', self.work, '-o', self.out, *extra)]))

    def run_update(self, app):
        return self.said(lambda: self.build.update(app, self.work))

    def said(self, action):
        """What build.py and update_runtime.py print, and their exit code."""
        text, code = io.StringIO(), 0
        with contextlib.redirect_stdout(text):
            try:
                action()
            except ValueError as error:   # what update_runtime.py turns into the ERROR line MNG Launcher shows
                print(f'ERROR: {error}')
                code = 1
        return code, text.getvalue()

    def fail_at(self, step):
        self.failing = step

    def check_signature(self):
        with mock.patch.object(self.build, 'BUNDLE_ID', self.build.GAME['bundle_id'], create=True):
            super().check_signature()

    # --- its own ----------------------------------------------------------------------------------------------------------

    def test_the_add_ons_of_the_installed_app_stay(self):
        self.installed()
        self.assertTrue((self.out / f'{CARRIED}/aoc/1/index.json').is_file())
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertTrue((self.out / f'{CARRIED}/aoc/1/index.json').is_file())
        self.assertIn('3/5 add-ons: 1 kept', text)

    def test_the_add_ons_are_in_bundles_the_app_s_signature_does_not_read(self):
        """The four packs are 4.4 GB: loose in the app, every packaging and update read them (2026-12-23)."""
        self.installed()
        addon = self.out / f'{CARRIED}/aoc/1'
        self.assertTrue(addon.is_symlink())
        self.assertEqual(addon.resolve().relative_to(self.out).parts[:3], ('Contents', 'Helpers', 'GameData-2.2.1-aoc1.bundle'))
        self.assertEqual([name for name in self.build.bundle.sealed_files(self.out) if 'index.json' in name and 'aoc' in name], [])
        file = (addon / 'index.json').stat()
        self.assertEqual(self.make_again()[0], 0)
        now = (addon / 'index.json').stat()
        self.assertEqual((now.st_ino, now.st_mtime_ns), (file.st_ino, file.st_mtime_ns), 'the installed files stay')

    def test_a_file_finder_left_beside_the_add_ons_does_not_stop_an_update(self):
        self.installed()
        (self.work / 'extracted/aoc/.DS_Store').write_bytes(b'Finder')
        (self.work / 'extracted/aoc/.2.partial').mkdir()   # what a stopped extraction leaves
        for _ in range(2):   # the app then carries the file too
            code, text = self.make_again()
            self.assertEqual(code, 0, text)
            self.assertTrue((self.out / f'{CARRIED}/aoc/1').is_symlink())
            self.assertEqual(self.build.blocker(self.out, self.work), '')
        self.assertFalse((self.work / 'extracted/aoc/.2.partial').exists())

    def test_an_app_with_loose_add_ons_gets_the_bundles_in_its_next_update(self):
        self.installed()
        self.before.unlink()
        addon = self.out / f'{CARRIED}/aoc/1'
        files = addon.resolve()
        addon.unlink()
        shutil.copytree(files, addon)
        shutil.rmtree(files.parents[2])
        self.build.bundle.sign(self.out, self.build.GAME['bundle_id'], deep=False)
        self.assertEqual(self.build.blocker(self.out, self.work), '')
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertTrue(addon.is_symlink())
        self.assertTrue((addon / 'index.json').is_file())

    def test_an_app_whose_add_ons_left_the_work_folder_is_not_updated_without_them(self):
        """A build of 1.0.0 in the same work folder removes them: an update would take them from the player."""
        self.installed()
        shutil.rmtree(self.work / 'extracted/aoc')
        self.assertEqual(self.build.blocker(self.out, self.work),
                         'the work folder has no add-on 1: a full build is required')
        self.assertEqual(self.make_again()[0], 1)
        self.as_it_was()

    def test_an_add_on_whose_extraction_was_stopped_is_left_out(self):
        self.installed()
        self.write(self.work / 'extracted/aoc/.incoming-2/romfs.bin', b'half of it')
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual([p.name for p in (self.out / f'{CARRIED}/aoc').iterdir()], ['1'])

    def test_an_app_of_1_0_0_is_updated_as_1_0_0(self):
        """Its work folder may hold 2.2.1 too, with its add-ons: they stay there and out of this app."""
        self.assertEqual(self.full_build()[0], 0)
        kept = self.tmp / 'aoc of 2.2.1'
        shutil.copytree(self.work / 'extracted/aoc', kept)
        self.assertEqual(self.full_build(base_only=True)[0], 0)
        shutil.copytree(kept, self.work / 'extracted/aoc', dirs_exist_ok=True)
        for path in self.game_files():
            path.unlink()
        self.forget()
        self.assertEqual(update_runtime.plan(self.out)['version'], 'v0')
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())['CFBundleShortVersionString'], '1.0.0')
        self.assertEqual({word for word in self.step_words() if word.startswith('VERSION=')}, {'VERSION=v100'})
        self.assertFalse((self.out / f'{CARRIED}/aoc').exists())
        self.assertTrue((self.work / 'extracted/aoc/1/index.json').is_file(), 'an update clears no data')

    def test_the_app_still_says_which_files_it_was_built_from(self):
        self.installed()
        info = self.out / self.build.BUILD_INFO
        before = json.loads(info.read_text())['inputs']
        self.assertEqual(before, {'game': str(self.game), 'update': str(self.update), 'dlc': [str(self.dlc)]})
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual(json.loads(info.read_text())['inputs'], before)

    def test_an_app_of_another_version_is_not_updated(self):
        self.installed()
        plist = self.out / 'Contents/Info.plist'
        plist.write_bytes(plistlib.dumps({**plistlib.loads(plist.read_bytes()), 'CFBundleShortVersionString': '2.1.0'}))
        self.assertIn('the app is 2.1.0: a full build is required', self.build.blocker(self.out, self.work))
        self.assertEqual(update_runtime.plan(self.out)['kind'], 'full')


if __name__ == '__main__':
    unittest.main()
