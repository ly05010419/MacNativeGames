"""ARK: Survival Evolved's express update (games/ark/build.py blocker / update), without game files: the installed app made
again from its work folder, with the DLC packs it carries and its RomFS where it was (tests/port_update_cases.py). Every
tool of the build is a stand-in; the packing (games/ark/scripts/package_app.py) and codesign are real."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from port_update_cases import UpdateCases  # noqa: E402

DATA = 'extracted/v1114112'
MODULES = ('sdk', 'subsdk0', 'main')
IMAGE = b'the RomFS image'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@unittest.skipUnless(sys.platform == 'darwin', 'codesign')
class Update(UpdateCases, unittest.TestCase):
    GAME, VERSION = 'ark', 'v1114112'
    STEPS = ('prepare-runtime', 'prepare-romfs', 'build-runtime', 'package-app')
    IMAGE = f'{DATA}/romfs/romfs.bin'
    PINNED = (f'{DATA}/exefs/main', IMAGE, f'{DATA}/romfs/index.json')
    NEEDED = (f'{DATA}/exefs/subsdk0', f'{DATA}/aoc/2.img', *PINNED)
    REWRITTEN = 'rewritten/v1114112/main.patched.bin'
    REWRITE = 'rewrite-main'
    FAILED = r'(?m)^ERROR: package-app failed'

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.build = load('games/ark/build.py', 'ark_update_build')
        self.packing = load('games/ark/scripts/package_app.py', 'ark_update_packing')
        self.game, self.dlc, self.keys = (self.tmp / name for name in ('game.xci', 'dlc.nsp', 'the keys'))
        for path in self.game_files():
            path.write_bytes(b'HEAD' + path.name.encode())
        self.work, self.out = self.tmp / 'work', self.tmp / 'apps/ARK Survival Evolved.app'
        self.calls, self.failing, self.index = [], None, b'the index of the image'
        pins = {'exefs_sha256': {n: digest(self.code(n)) for n in ('main', 'main.npdm', 'rtld', 'sdk', 'subsdk0')},
                'rewritten_sha256': {f'{n}.patched.bin': digest(self.code(n, 'rewritten')) for n in MODULES}}
        programs = types.SimpleNamespace(**{**vars(subprocess), 'run': self.run_program})
        for thing, name, value in ((self.build, 'PINS', pins), (self.build, '_ensure_work_tree', self.source_tree),
                                   (self.build, 'subprocess', programs), (self.build.adapter, 'run_logged', self.run_tool),
                                   (self.build.adapter, 'python_for', lambda work, **_: Path(sys.executable)),
                                   (self.packing.bundle, 'register', mock.Mock())):
            patcher = mock.patch.object(thing, name, value, create=name == 'PINS')
            patcher.start()
            self.addCleanup(patcher.stop)
        prefixes = mock.patch.dict(os.environ, OPUS_PREFIX='/deps/opus', VPX_PREFIX='/deps/vpx')
        prefixes.start()
        self.addCleanup(prefixes.stop)

    @staticmethod
    def code(name, what='code'):
        return f'{what} {name}'.encode()

    @staticmethod
    def write(path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def source_tree(self, work):
        (work / 'src').mkdir(parents=True, exist_ok=True)
        return work / 'src'

    def run_program(self, cmd, *args, **options):
        """build.py's subprocess.run: the icon's extraction leaves an icon, the rest runs."""
        words = [str(c) for c in cmd]
        if any(word.endswith('extract_app_icon.py') for word in words):
            self.calls.append(('icon', words))
            self.write(Path(words[words.index('--output') + 1]), b'icns the icon of the game')
            return subprocess.CompletedProcess(words, 0)
        return subprocess.run(cmd, *args, **options)

    def run_tool(self, cmd, work, name, env=None, cwd=None):
        """adapter.run_logged: what each step's tool leaves in the work folder."""
        words = [str(c) for c in cmd]
        self.calls.append((name, words))
        if name == self.failing:
            raise ValueError(f'{name} failed (full output: {work}/logs/{name}.log)\nthe tool said why')
        tables = work / 'build/game-data/v1114112'
        if name == 'extract-exefs':
            for file in self.build.PINS['exefs_sha256']:
                self.write(work / DATA / 'exefs' / file, self.code(file))
        elif name == 'extract-romfs':
            self.write(work / self.IMAGE, IMAGE)
            self.write(work / DATA / 'romfs/index.json', json.dumps(
                {'status': 'pass', 'romfs_size': len(IMAGE), 'romfs_sha256': digest(IMAGE), 'files': []}).encode())
        elif name == 'extract-aoc':   # a pack per DLC file, and the first in the game file
            for pack in range(1, 1 + len(words[2:words.index('--keys')])):
                self.write(work / DATA / f'aoc/{pack}.img', f'pack {pack}'.encode())
        elif name.startswith('rewrite-'):
            self.write(Path(words[3]) / f'{words[4]}.patched.bin', self.code(words[4], 'rewritten'))
        elif name == 'prepare-runtime':
            self.write(tables / 'runtime-tables.bin', b'tables')
        elif name == 'prepare-romfs':
            index = work / DATA / 'romfs/runtime-index.bin'
            if not index.is_file() or index.read_bytes() != self.index:   # as the script does
                self.write(index, self.index)
            self.write(tables / 'romfs-config.txt', f'ROMFS_IMAGE_SIZE {len(IMAGE)}\nROMFS_IMAGE_SHA256 {digest(IMAGE)}\n'.encode())
        elif name == 'build-runtime':
            self.write(work / 'prebuilt/macos-arm64/totk_xlate', b'the translator')
            self.write(work / 'build/ark-native', Path('/usr/bin/true').read_bytes())
            (work / 'build/ark-native').chmod(0o755)
        elif name == 'package-app':
            with mock.patch.object(sys, 'argv', words[1:]):
                self.packing.main()

    # --- UpdateCases' hooks -----------------------------------------------------------------------------------------------

    def step_names(self):
        """The two tables are made at the same time, in either order: here in that of STEPS."""
        names = super().step_names()
        for at in range(len(names) - 1):
            if names[at:at + 2] == ['prepare-romfs', 'prepare-runtime']:
                names[at:at + 2] = ['prepare-runtime', 'prepare-romfs']
        return names

    def game_files(self):
        return self.game, self.dlc, self.keys

    def full_build(self, *extra, dlc=None):
        given = [word for path in ([self.dlc] if dlc is None else dlc) for word in ('--dlc', path)]
        text = io.StringIO()
        with contextlib.redirect_stdout(text), contextlib.redirect_stderr(text):
            code = self.build.main([str(a) for a in (self.game, '-k', self.keys, *given, '--work', self.work,
                                                     '-o', self.out, *extra)])
        return code, text.getvalue()

    def forget(self):
        self.calls.clear()
        self.packing.bundle.register.reset_mock()

    def check_registered(self):
        self.packing.bundle.register.assert_called_once_with(self.out.resolve())

    def fail_at(self, step):
        self.failing = step

    # --- its own ----------------------------------------------------------------------------------------------------------

    def packs(self):
        return sorted(p.name for p in (self.out / f'Contents/Resources/totk/{DATA}/aoc').iterdir())

    def info(self):
        return plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())

    def sealed_data(self):
        return sorted(p.name for p in (self.work / 'build/ark-helper-bundles').glob('ARKData-*'))

    def test_the_dlc_packs_of_the_installed_app_stay(self):
        self.installed()
        self.assertEqual(self.packs(), ['1.img', '2.img'])
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual(self.packs(), ['1.img', '2.img'])

    def test_dlc_given_to_a_later_build_reaches_the_app(self):
        """Until 2026-12-23 any pack in the work folder counted as all of them."""
        self.assertEqual(self.full_build(dlc=[])[0], 0)
        self.assertEqual(self.packs(), ['1.img'])
        code, text = self.full_build()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.packs(), ['1.img', '2.img'])
        self.forget()
        self.assertEqual(self.full_build()[0], 0)
        self.assertNotIn('extract-aoc', self.step_names())

    def test_packs_of_an_extraction_that_was_stopped_are_taken_out_again(self):
        self.write(self.work / DATA / 'aoc/1.img', b'pack 1')   # it had not come to the second one
        self.assertEqual(self.full_build()[0], 0)
        self.assertEqual(self.packs(), ['1.img', '2.img'])

    def test_the_system_fonts_of_the_installed_app_stay(self):
        fonts = self.tmp / 'fonts'
        self.write(fonts / 'manifest.json', b'{"status": "pass"}')
        self.write(fonts / '0-a.bfttf', b'a font')
        with mock.patch.object(self, 'full_build', lambda full=self.full_build: full('--shared-fonts', fonts)):
            self.installed()
        self.assertEqual(self.make_again()[0], 0)
        self.assertTrue((self.out / 'Contents/Resources/totk/extracted/firmware/shared-fonts/0-a.bfttf').is_file())
        shutil.rmtree(self.work / 'extracted/firmware')
        self.assertEqual(self.build.blocker(self.out, self.work), 'the work folder has no system fonts: a full build is required')

    def image(self):
        """The image in the installed app: which file it is, and that by the receipt of its packing (runtime/romfs.c
        packaged_proof_matches: the game does not read 14 GB again at its start when they are the same)."""
        at = (self.out / f'Contents/Resources/totk/{DATA}/romfs/romfs.bin').stat()
        receipt = struct.unpack('<16s64sQQQqq', (self.out / 'Contents/Resources/totk/build/game-data/v1114112/romfs-packaged-v2').read_bytes())
        return (at.st_dev, at.st_ino, at.st_size, at.st_mtime_ns, at.st_ctime_ns), receipt[2:]

    def test_the_app_folder_and_its_image_stay_and_the_receipt_names_that_image(self):
        """macOS checks a new .app folder whole at its first start, and the game an image its receipt does not name."""
        self.installed()
        folder, (image, receipt) = self.out.stat().st_ino, self.image()
        self.assertEqual(receipt, image)
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.out.stat().st_ino, folder)
        self.assertEqual(self.image(), (image, image))
        subprocess.run(['codesign', '--verify', '--strict', str(self.out)], check=True, capture_output=True)

    def test_a_new_image_comes_with_its_own_receipt(self):
        self.installed()
        before, folder = self.image()[0], self.out.stat().st_ino
        self.index = b'the index as the new code writes it'   # sealed again, so the bundle with the image is a new one
        self.assertEqual(self.make_again()[0], 0)
        image, receipt = self.image()
        self.assertNotEqual(image, before)
        self.assertEqual((receipt, self.out.stat().st_ino), (image, folder))

    def test_an_image_changed_since_it_was_packed_gets_no_new_receipt(self):
        """The game then reads all of it at its start and says what is wrong."""
        self.installed()
        path = self.out / f'Contents/Resources/totk/{DATA}/romfs/romfs.bin'
        path.write_bytes(b'x' * len(IMAGE))
        self.assertEqual(self.make_again()[0], 0)
        image, receipt = self.image()
        self.assertNotEqual(receipt, image)

    def test_a_romfs_kept_outside_the_app_stays_outside(self):
        with mock.patch.object(self, 'full_build', lambda full=self.full_build: full('--external-romfs')):
            self.installed()
        folder = str((self.work / DATA / 'romfs').resolve())
        self.assertEqual(self.info()['MNGGameDataFolder'], folder)
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.info()['MNGGameDataFolder'], folder)
        self.assertFalse((self.out / f'Contents/Resources/totk/{DATA}/romfs/romfs.bin').exists())

    def test_the_icon_is_the_games_also_when_the_work_folder_has_none(self):
        self.installed()
        (self.work / 'build/AppIcon.icns').unlink()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual((self.out / 'Contents/Resources/AppIcon.icns').read_bytes(), b'icns the icon of the game')

    def test_unchanged_data_is_not_sealed_again(self):
        """It is the whole game: read again it would take minutes. New code that lists the image another way does seal it."""
        self.installed()
        before = self.sealed_data()
        self.assertEqual(len(before), 1)
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual(self.sealed_data(), before)
        self.index = b'the index as the new code writes it'
        self.assertEqual(self.make_again()[0], 0)
        self.assertNotEqual(self.sealed_data(), before)
        self.assertEqual((self.out / f'Contents/Resources/totk/{DATA}/romfs/runtime-index.bin').read_bytes(), self.index)

    def test_a_full_build_names_a_file_that_is_not_there(self):
        """One ERROR line before any step, not a Python traceback in the middle of them."""
        missing = self.tmp / 'moved away'
        for code, text in (self.full_build(dlc=[self.dlc, missing]), self.full_build('--shared-fonts', missing)):
            self.assertEqual(code, 1, text)
            self.assertRegex(text, rf'(?m)^ERROR: no such (file|folder): {missing}$')
        self.assertEqual(self.calls, [])

    def test_a_full_build_rewrites_with_a_new_rewriter_too(self):
        """Until 2026-12-23 it asked only whether the rewritten files were there."""
        self.assertEqual(self.full_build()[0], 0)
        self.new_rewriter()
        self.forget()
        code, text = self.full_build()
        self.assertEqual(code, 0, text)
        self.assertIn('rewrite-main', self.step_names())
        self.assertIn('prepare-runtime', self.step_names())
        self.assertNotIn('extract-romfs', self.step_names())

    def test_the_script_that_lists_the_image_leaves_an_equal_list_alone(self):
        tree = self.tmp / 'tree'
        script = tree / 'scripts/prepare_romfs_backend.py'
        script.parent.mkdir(parents=True)
        shutil.copyfile(ROOT / 'games/ark/scripts/prepare_romfs_backend.py', script)
        folder = tree / DATA / 'romfs'
        self.write(folder / 'romfs.bin', IMAGE)
        self.write(folder / 'index.json', json.dumps({'status': 'pass', 'romfs_size': len(IMAGE), 'romfs_sha256': digest(IMAGE),
                                                      'files': [{'path': 'a', 'offset': 0, 'size': 3}]}).encode())
        run = [sys.executable, '-B', str(script), '--version', 'v1114112']
        subprocess.run(run, check=True, capture_output=True)
        index = folder / 'runtime-index.bin'
        os.utime(index, (1, 1))
        made = index.read_bytes()
        subprocess.run(run, check=True, capture_output=True)
        self.assertEqual((index.stat().st_mtime, index.read_bytes()), (1, made))
        index.write_bytes(b'of other code')
        subprocess.run(run, check=True, capture_output=True)
        self.assertEqual(index.read_bytes(), made)


if __name__ == '__main__':
    unittest.main()
