"""tools/port_app/game_data.py: a port's app carries its RomFS image as a signed bundle of its own
(Contents/Helpers/GameData-<version>.bundle, opened through a link at its usual place), signed once in the work folder and
kept while the image is the same, as Tears of the Kingdom's build_app.py data_bundle does (user 2026-12-09: "统一 以后
不要问我 必须和 塞尔达 统一！！！"). Mario Kart 8 Deluxe's app carried its 12 GB image loose: every packaging hashed it for
the app's seal and again for the --deep check.

What it rests on is tried here with codesign itself: an app signed and checked without --deep takes a nested bundle by
its cdhash and does not read the files in it (a byte changed in the image: the app still checks, --deep refuses it)."""
import contextlib
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.port_app import bundle, game_data  # noqa: E402

BUNDLE_ID = 'org.macnativegames.porttest'
DATA = b'romfs image bytes ' * 64


def touch_later(path):
    s = os.stat(path)
    os.utime(path, ns=(s.st_atime_ns, s.st_mtime_ns + 5_000_000_000))


def verify(path, *deep):
    return subprocess.run(['codesign', '--verify', *deep, '--strict', str(path)], capture_output=True, text=True)


class Temp(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        quiet = mock.patch.object(game_data, 'say')
        quiet.start()
        self.addCleanup(quiet.stop)
        self.image = self.root / 'work/romfs/romfs.bin'
        self.image.parent.mkdir(parents=True)
        self.image.write_bytes(DATA)
        self.sha = hashlib.sha256(DATA).hexdigest()

    def make(self, version='4.0.1', bundle_id=BUNDLE_ID, sha=None):
        return game_data.data_bundle(self.image, sha or self.sha, self.root / 'work/build/data-bundles', version, bundle_id,
                                     self.root / 'logs')

    def app(self, name='Port Test.app'):
        app = self.root / name
        (app / 'Contents/MacOS').mkdir(parents=True)
        subprocess.run(['xcrun', 'clang', '-x', 'c', '-', '-o', str(app / 'Contents/MacOS/PortTest')],
                       input=b'int main(void) { return 0; }\n', check=True, capture_output=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
            CFBundleExecutable='PortTest', CFBundleIdentifier=BUNDLE_ID, CFBundleName='Port Test', CFBundlePackageType='APPL',
            CFBundleShortVersionString='1', CFBundleVersion='1')))
        return app


class DataBundle(Temp):
    """Signed once in the work folder and kept while the image is the same (build_app.data_bundle)."""

    def test_signed_once_and_kept(self):
        helper = self.make()
        self.assertEqual(helper, self.root / 'work/build/data-bundles/GameData-4.0.1.bundle')
        self.assertEqual(verify(helper).returncode, 0)
        self.assertEqual((helper / game_data.IMAGE).read_bytes(), DATA)
        info = plistlib.loads((helper / 'Contents/Info.plist').read_bytes())
        self.assertEqual((info['CFBundleIdentifier'], info['CFBundlePackageType']), (f'{BUNDLE_ID}.data.4.0.1', 'BNDL'))
        stamp = json.loads(helper.with_name(helper.name + '.json').read_text())
        self.assertEqual(stamp, game_data.stamp_of(self.image, self.sha))
        self.assertEqual(stamp['format'], 2)
        inode = os.stat(helper).st_ino
        with mock.patch.object(game_data, 'seal') as seal:
            self.assertEqual(os.stat(self.make()).st_ino, inode)
        seal.assert_not_called()   # the same image: the 12 GB are not hashed again
        self.assertEqual(list(helper.parent.glob('*.partial-*')) + list(helper.parent.glob('*.tmp')), [])

    def test_the_reason_it_is_made_again(self):
        said = []
        with mock.patch.object(game_data, 'say', side_effect=said.append):
            self.make()
            self.assertIn('there is none in this work folder', said[-1])
            touch_later(self.image)   # extracted again: the same bytes, another file
            self.make()
            self.assertIn('the image was written again', said[-1])
            self.make(sha='f' * 64)
            self.assertIn('another version', said[-1])
            self.make(bundle_id='org.macnativegames.other', sha='f' * 64)
            self.assertIn('of another app or version', said[-1])
        info = plistlib.loads((self.root / 'work/build/data-bundles/GameData-4.0.1.bundle/Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleIdentifier'], 'org.macnativegames.other.data.4.0.1')

    def test_a_stopped_packagings_partial_bundle_and_no_digest(self):
        stale = self.root / 'work/build/data-bundles/GameData-4.0.1.bundle.partial-1'
        (stale / 'Contents').mkdir(parents=True)
        self.make()
        self.assertFalse(stale.exists())
        for wrong in (None, '', 'abc'):
            with self.assertRaises(ValueError):
                game_data.data_bundle(self.image, wrong, self.root / 'w', '1', BUNDLE_ID, self.root / 'logs')

    def test_the_same_bundle_as_build_app(self):
        import build_app
        self.assertEqual(game_data.info(BUNDLE_ID, '4.0.1'), build_app.data_bundle_info(BUNDLE_ID, '4.0.1', '4.0.1'))
        app = self.root / 'Z.app'
        self.assertEqual(build_app.app_game_data(app, '4.0.1'), app / 'Contents/Helpers/GameData-4.0.1.bundle')
        self.assertIn("image = bundle / 'Contents/Resources/romfs.bin'", Path(build_app.__file__).read_text())
        self.assertEqual(game_data.IMAGE, 'Contents/Resources/romfs.bin')
        self.assertIn('dict(format=2, size=st.st_size, mtime_ns=st.st_mtime_ns, sha256=sha)', Path(build_app.__file__).read_text())


class InTheApp(Temp):
    """In the app's Contents/Helpers, opened through a relative link; the app signed and checked without --deep."""

    def test_the_game_opens_the_image_through_the_link(self):
        helper, app = self.make(), self.app()
        link = app / 'Contents/Resources/game/romfs/romfs.bin'
        target = game_data.place(helper, app, link)
        self.assertEqual(target, app / 'Contents/Helpers/GameData-4.0.1.bundle')
        self.assertTrue(link.is_symlink())
        self.assertFalse(os.path.isabs(os.readlink(link)), 'relative: the app moves')
        self.assertEqual(link.resolve(), (target / game_data.IMAGE).resolve())
        self.assertEqual(link.read_bytes(), DATA)
        bundle.sign(app, BUNDLE_ID, deep=False)
        self.assertEqual(verify(app).returncode, 0, verify(app).stderr)
        seal = bundle.sealed_files(app)
        self.assertEqual(set(seal['Helpers/GameData-4.0.1.bundle']), {'cdhash', 'requirement'})
        self.assertEqual(seal['Resources/game/romfs/romfs.bin'], {'symlink': os.readlink(link)})
        shown = subprocess.run(['codesign', '-dv', str(target)], capture_output=True, text=True).stderr
        self.assertIn(f'Identifier={BUNDLE_ID}.data.4.0.1', shown, 'the bundle keeps its own signature')

    def test_the_app_is_signed_and_checked_by_the_bundle_s_cdhash_not_its_files(self):
        """What the bundle is for: codesign does not read the image when it signs or checks the app (without --deep)."""
        helper, app = self.make(), self.app()
        game_data.place(helper, app, app / 'Contents/Resources/game/romfs/romfs.bin')
        bundle.sign(app, BUNDLE_ID, deep=False)
        image = app / 'Contents/Helpers/GameData-4.0.1.bundle' / game_data.IMAGE
        with open(image, 'r+b') as f:   # a byte of the image changed after the bundle was signed
            f.seek(7)
            f.write(b'X')
        self.assertEqual(verify(app).returncode, 0, 'the app check takes the bundle by its cdhash')
        self.assertNotEqual(verify(app, '--deep').returncode, 0, '--deep reads the image')
        bundle.sign(app, BUNDLE_ID, deep=False)   # nor does signing the app read it
        self.assertEqual(verify(app).returncode, 0)
        self.assertEqual(bundle.VERIFY, ('codesign', '--verify', '--strict'))

    def test_the_installed_app_keeps_its_image_when_the_new_one_carries_the_same(self):
        """bundle.install_app keeps the installed app's bundle (the same seal entry): the image keeps its inode, so the
        runtime's record of its full hash (runtime/romfs.c proof_for: device, inode, times) still holds."""
        helper = self.make()
        out = self.root / 'apps/Port Test.app'
        out.parent.mkdir()
        removed = []
        with mock.patch.object(bundle, 'remove_in_background', side_effect=lambda p: (removed.append(p), shutil.rmtree(p))):
            for run in range(2):
                with mock.patch('builtins.print'), bundle.staged(out) as stage:   # install_app's report
                    self.app(f'built-{run}.app').rename(stage)
                    game_data.place(helper, stage, stage / 'Contents/Resources/game/romfs/romfs.bin')
                    (stage / 'Contents/Resources/run.txt').write_text(str(run))   # the new app differs elsewhere
                    bundle.sign(stage, BUNDLE_ID, deep=False)
                    bundle.verify_signature(stage)
                image = out / 'Contents/Helpers/GameData-4.0.1.bundle' / game_data.IMAGE
                if run == 0:
                    first = os.stat(image).st_ino
        self.assertEqual(os.stat(image).st_ino, first, 'the installed image stays')
        self.assertEqual((out / 'Contents/Resources/run.txt').read_text(), '1')
        self.assertEqual(verify(out).returncode, 0)

    def test_a_link_left_from_a_loose_image_is_replaced(self):
        helper, app = self.make(), self.app()
        loose = app / 'Contents/Resources/game/romfs/romfs.bin'
        loose.parent.mkdir(parents=True)
        loose.write_bytes(b'old')
        game_data.place(helper, app, loose)
        self.assertTrue(loose.is_symlink())
        self.assertEqual(loose.read_bytes(), DATA)



class AddOnContent(Temp):
    """A pack of add-on content a port extracted into files (Xenoblade Chronicles 3's, 4.4 GB) goes into the app as
    build_app.py's packs do (tests/test_addon_bundles.py): in a signed bundle of its own, its usual place a link to it."""
    FILES = {'index.json': b'{}', 'romfs/dlc.arh': b'header', 'romfs/a/dlc.ard': b'archive' * 99}

    def setUp(self):
        super().setUp()
        self.pack = self.root / 'work/aoc/4'
        for name, data in self.FILES.items():
            (self.pack / name).parent.mkdir(parents=True, exist_ok=True)
            (self.pack / name).write_bytes(data)

    def sign_pack(self):
        return game_data.folder_bundle(self.pack, '4', self.root / 'work/build/data-bundles', '4.0.1', BUNDLE_ID, self.root / 'logs')

    def carry(self, app):
        packs = app / 'Contents/Resources/game/extracted/aoc'
        shutil.copytree(self.pack.parent, packs)   # as make app puts them there
        game_data.carry_packs(app, self.pack.parent, packs, '4.0.1', BUNDLE_ID, self.root / 'work', logs=self.root / 'logs')
        return packs / '4'

    def test_the_packs_the_app_has_and_no_other(self):
        """The bundle of a pack no longer given goes, as its files went; the folder may hold more than packs (Finder's)."""
        shutil.copytree(self.pack, self.pack.with_name('1'))
        (self.pack.parent / '.DS_Store').write_bytes(b'Finder')
        self.make()
        app = self.app()
        packs = self.carry(app).parent
        bundles = self.root / 'work/build/data-bundles'
        self.assertEqual(sorted(p.name for p in packs.iterdir() if p.is_symlink()), ['1', '4'])
        self.assertEqual({p.name for p in bundles.glob('*.bundle')},
                         {'GameData-4.0.1.bundle', 'GameData-4.0.1-aoc1.bundle', 'GameData-4.0.1-aoc4.bundle'})
        shutil.rmtree(self.pack)
        self.carry(self.app('Another.app'))
        self.assertEqual({p.name for p in bundles.iterdir()}, {f'GameData-4.0.1{name}.bundle{record}' for name in ('', '-aoc1')
                                                               for record in ('', '.json')})
        game_data.carry_packs(self.app('Older.app'), self.root / 'none', self.root / 'none', '4.0.0', BUNDLE_ID, self.root / 'work')
        self.assertEqual({p.name for p in bundles.glob('*.bundle')}, {'GameData-4.0.1.bundle'}, 'a version without add-ons')

    def test_signed_once_and_kept_while_every_file_is_the_same(self):
        helper = self.sign_pack()
        self.assertEqual(verify(helper).returncode, 0)
        with mock.patch.object(game_data, 'seal', side_effect=AssertionError('nothing changed')):
            self.assertEqual(self.sign_pack(), helper)
        for change in (lambda: touch_later(self.pack / 'romfs/a/dlc.ard'), lambda: (self.pack / 'romfs/new').write_bytes(b''),
                       lambda: (self.pack / 'romfs/new').rename(self.pack / 'romfs/a/new')):
            change()
            with mock.patch.object(game_data, 'seal', wraps=game_data.seal) as seal:
                self.sign_pack()
            seal.assert_called_once()
        self.assertEqual(verify(helper).returncode, 0)

    def test_the_same_bundle_as_build_app(self):
        import build_app
        helper = self.sign_pack()
        self.assertEqual(helper.name, build_app.data_bundle_name('4.0.1', '4'))
        self.assertEqual((helper / 'Contents/Info.plist').read_bytes(), build_app.data_bundle_info(BUNDLE_ID, '4.0.1', '4.0.1', '4'))

    def test_the_app_s_signature_does_not_read_it(self):
        app = self.app()
        link = self.carry(app)
        self.assertTrue(link.is_symlink())
        self.assertFalse(os.path.isabs(os.readlink(link)), 'relative: the app moves')
        self.assertEqual({p.relative_to(link.resolve()).as_posix(): p.read_bytes() for p in link.resolve().rglob('*') if p.is_file()},
                         self.FILES)
        bundle.sign(app, BUNDLE_ID, deep=False)
        self.assertEqual(verify(app).returncode, 0, verify(app).stderr)
        seal = bundle.sealed_files(app)
        self.assertEqual(set(seal['Helpers/GameData-4.0.1-aoc4.bundle']), {'cdhash', 'requirement'})
        self.assertEqual([name for name in seal if 'extracted/aoc' in name], ['Resources/game/extracted/aoc/4'])
        with open(link / 'romfs/a/dlc.ard', 'r+b') as f:
            f.write(b'X')
        self.assertEqual(verify(app).returncode, 0, 'the app check takes the bundle by its cdhash')
        self.assertNotEqual(verify(link.resolve().parents[2]).returncode, 0, 'the bundle still has a seal of its own')

    def test_the_installed_app_keeps_its_files(self):
        out = self.root / 'apps/Port Test.app'
        out.parent.mkdir()
        with mock.patch.object(bundle, 'remove_in_background', side_effect=shutil.rmtree):
            for run in range(2):
                with mock.patch('builtins.print'), bundle.staged(out) as stage:
                    self.app(f'built-{run}.app').rename(stage)
                    self.carry(stage)
                    bundle.sign(stage, BUNDLE_ID, deep=False)
                    bundle.verify_signature(stage)
                file = out / 'Contents/Resources/game/extracted/aoc/4/romfs/a/dlc.ard'
                if run == 0:
                    first = os.stat(file).st_ino
        self.assertEqual(os.stat(file).st_ino, first)
        self.assertEqual(verify(out).returncode, 0)


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Odyssey(Temp):
    """games/odyssey/scripts/package_native_app.py: the merged image's SHA-256 is its index's, which must be the pinned one
    (as scripts/prepare_runtime.py checks), and the image goes to its GameData bundle, opened through romfs/romfs.bin."""

    def test_the_index_must_be_the_pinned_one_and_the_image_goes_to_its_bundle(self):
        work = self.root / 'odyssey-work'
        romfs = work / 'extracted/local/romfs'
        romfs.mkdir(parents=True)
        (romfs / 'romfs.bin').write_bytes(DATA)
        pins = self.root / 'expected.json'
        pins.write_text(json.dumps({'romfs': {'size': len(DATA), 'sha256': self.sha}}))
        with mock.patch.dict(os.environ, {'ODYSSEY_WORK': str(work), 'ODYSSEY_APP': str(self.root / 'Odyssey.app')}):
            package = load('odyssey_package_game_data', 'games/odyssey/scripts/package_native_app.py')
        good = {'status': 'pass', 'romfs_sha256': self.sha, 'romfs_size': len(DATA)}
        with mock.patch.object(package, 'EXPECTED', pins):
            for index in (None, {**good, 'romfs_sha256': '0' * 64}, {**good, 'status': 'fail'}, {**good, 'romfs_size': 1}):
                with self.subTest(index=index):
                    if index is None:
                        (romfs / 'index.json').unlink(missing_ok=True)
                    else:
                        (romfs / 'index.json').write_text(json.dumps(index))
                    with self.assertRaises(ValueError):
                        package.romfs_sha256(romfs)
            (romfs / 'index.json').write_text(json.dumps(good))
            self.assertEqual(package.romfs_sha256(romfs), self.sha)
            app = self.app('Odyssey.app.partial')
            game = app / 'Contents/Resources/game'
            with mock.patch.object(package, 'game_version', return_value='1.3.0'):
                package.place_game_data(app, game)
        link = game / 'romfs/romfs.bin'
        self.assertTrue(link.is_symlink())
        self.assertEqual(link.resolve(), (app / 'Contents/Helpers/GameData-1.3.0.bundle' / game_data.IMAGE).resolve())
        stamp = json.loads((package.BUILD / 'build/data-bundles/GameData-1.3.0.bundle.json').read_text())
        self.assertEqual(stamp['sha256'], self.sha)


class Kirby(Temp):
    """games/kirby/scripts/package_native_app.py: the verified inputs go into the app as before, but the image, which goes
    to its GameData bundle with the pinned SHA-256 verify_inputs checked it against."""

    def test_the_image_is_not_cloned_but_bundled(self):
        package = load('kirby_package_game_data', 'games/kirby/scripts/package_native_app.py')
        work, data_work = self.root / 'kwork', self.root / 'kdata'
        app = self.root / 'Kirby.app.partial'
        verified = {'romfs/romfs.bin': {'size': len(DATA), 'sha256': self.sha},
                    'romfs/runtime-index.bin': {'size': 1, 'sha256': '1' * 64},
                    'rewritten/main.patched.bin': {'size': 1, 'sha256': '2' * 64}, 'build/runtime_tables.h': {}}
        data = work / 'build/data-bundles/GameData-1.0.0.bundle'
        expected = {'version': '1.0.0', 'game': 'Kirby', 'title_id': '0', 'reference_commit': 'x'}
        with mock.patch.multiple(bundle, clone_file=mock.DEFAULT, compile_launcher=mock.DEFAULT, write_info=mock.DEFAULT,
                                 sign=mock.DEFAULT, verify_signature=mock.DEFAULT) as fake, \
                mock.patch.object(package, 'place_shader_data', return_value=False), \
                mock.patch.object(package, 'place_pipelines'), mock.patch.object(package, 'plain_identity', return_value={}), \
                mock.patch.object(game_data, 'data_bundle', return_value=data) as made, \
                mock.patch.object(game_data, 'place') as placed, mock.patch('os.symlink'), \
                mock.patch('os.access', return_value=True):   # the launcher and its link (not made here)
            (app / 'Contents/Resources').mkdir(parents=True)
            package.assemble(app, work, data_work, self.root / 'fonts', None, expected, verified, None, None, self.root / 'logs')
        cloned = [str(c.args[1]) for c in fake['clone_file'].call_args_list]
        self.assertFalse([c for c in cloned if c.endswith('romfs/romfs.bin')], 'the image is in the GameData bundle')
        self.assertTrue([c for c in cloned if c.endswith('romfs/runtime-index.bin')])
        made.assert_called_once_with(data_work / 'romfs/romfs.bin', self.sha, work / 'build/data-bundles', '1.0.0',
                                     package.BUNDLE_ID, self.root / 'logs')
        placed.assert_called_once_with(data, app, app / 'Contents/Resources/game/romfs/romfs.bin')
        fake['sign'].assert_called_once_with(app, package.BUNDLE_ID, deep=False)



class TheIndex(Temp):
    """game_data.index_sha256: the image's SHA-256 is its extraction index's, as the ports' prepare_runtime.py checks before
    it binds the runtime to the image; with a pin (Odyssey, Echoes of Wisdom) the index must name the pinned image."""

    def index(self, **fields):
        good = {'status': 'pass', 'romfs_sha256': self.sha, 'romfs_size': len(DATA)}
        (self.image.parent / 'index.json').write_text(json.dumps({**good, **fields}))

    def test_what_is_refused_and_what_is_taken(self):
        folder, pin = self.image.parent, {'size': len(DATA), 'sha256': self.sha}
        with self.assertRaisesRegex(ValueError, 'no extracted RomFS'):
            game_data.index_sha256(folder)
        for fields, why in (({'status': 'fail'}, 'did not finish'), ({'romfs_sha256': 'x' * 64}, 'no SHA-256'),
                            ({'romfs_sha256': None}, 'no SHA-256'), ({'romfs_size': len(DATA) + 1}, 'not the size')):
            with self.subTest(fields=fields):
                self.index(**fields)
                with self.assertRaisesRegex(ValueError, why):
                    game_data.index_sha256(folder)
        self.index(romfs_sha256='0' * 64)
        self.assertEqual(game_data.index_sha256(folder), '0' * 64, 'without a pin: what the index names')
        with self.assertRaisesRegex(ValueError, 'not the pinned one'):
            game_data.index_sha256(folder, pin)
        self.index()
        with self.assertRaisesRegex(ValueError, 'not the pinned one'):
            game_data.index_sha256(folder, {**pin, 'size': len(DATA) + 1})
        self.assertEqual(game_data.index_sha256(folder, pin), self.sha)
        self.assertEqual(game_data.index_sha256(folder), self.sha)


FAKE_BUNDLE = ('clone_file', 'clone_tree', 'compile_launcher', 'icon', 'bundle_info', 'deployment_target', 'source_commit',
               'write_info', 'sign', 'verify_signature')


class EchoesOfWisdom(Temp):
    """games/eow/scripts/package_app.py: the image's SHA-256 is its index's, which must be the pinned one; the image goes to
    its GameData bundle instead of being cloned loose, and the app is signed without --deep."""

    def setUp(self):
        super().setUp()
        self.package = load('eow_package_game_data', 'games/eow/scripts/package_app.py')

    def test_a_romfs_that_is_not_the_pinned_one_is_refused(self):
        work, pin = self.root / 'eow-work', self.package.EXPECTED['romfs']
        for name in self.package.EXPECTED['rewritten_sha256']:
            (work / 'rewritten/v110').mkdir(parents=True, exist_ok=True)
            (work / 'rewritten/v110' / name).write_bytes(b'module')
        romfs = work / 'extracted/v110/romfs'
        romfs.mkdir(parents=True)
        with open(romfs / 'romfs.bin', 'wb') as f:
            f.truncate(pin['size'])   # sparse: the pinned size without the bytes
        (romfs / 'runtime-index.bin').write_bytes(b'index')
        modules = mock.patch.object(self.package, 'sha256', side_effect=lambda p: self.package.EXPECTED['rewritten_sha256'][Path(p).name])
        with modules:
            (romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': '0' * 64, 'romfs_size': pin['size']}))
            with self.assertRaisesRegex(ValueError, 'not the pinned one'):
                self.package.verify(work)
            (romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': pin['sha256'], 'romfs_size': pin['size']}))
            with self.assertRaisesRegex(OSError, 'manifest.json'):   # past the RomFS: the fonts come next
                self.package.verify(work)

    def test_the_image_goes_to_its_bundle(self):
        work, stage = self.root / 'eow-work', self.root / 'EoW.app.partial'
        romfs, data = work / 'extracted/v110/romfs', work / 'build/data-bundles/GameData-1.1.0.bundle'
        with mock.patch.multiple(bundle, **{name: mock.DEFAULT for name in FAKE_BUNDLE}) as fake, \
                mock.patch.object(self.package, 'clone') as cloned, \
                mock.patch.object(game_data, 'data_bundle', return_value=data) as made, \
                mock.patch.object(game_data, 'place') as placed:
            fake['source_commit'].return_value = None
            fake['bundle_info'].return_value = {}
            self.package.assemble(stage, work, romfs, self.root / 'fonts', None, None, self.sha)
        targets = [str(c.args[1]) for c in cloned.call_args_list]
        self.assertFalse([t for t in targets if t.endswith('romfs/romfs.bin')], 'the image is in the GameData bundle')
        self.assertIn(str(stage / 'Contents/Resources/game/romfs/runtime-index.bin'), targets)
        made.assert_called_once_with(romfs / 'romfs.bin', self.sha, work / 'build/data-bundles', '1.1.0',
                                     self.package.BUNDLE_ID, work / 'logs')
        placed.assert_called_once_with(data, stage, stage / 'Contents/Resources/game/romfs/romfs.bin')
        fake['sign'].assert_called_once_with(stage, self.package.BUNDLE_ID, deep=False)


class PersonaFive(Temp):
    """games/p5r/scripts/package_app.py: no pinned image, so its SHA-256 is its index's (the one prepare_runtime.py builds
    into the runtime); the image goes to its GameData bundle and the app is signed without --deep."""

    def setUp(self):
        super().setUp()
        self.package = load('p5r_package_game_data', 'games/p5r/scripts/package_app.py')
        self.work = self.root / 'p5r-work'
        for name in ('build/p5r-native', 'build/shader-service/totk_xlate', 'build/spirv-cross/spirv-cross'):
            (self.work / name).parent.mkdir(parents=True, exist_ok=True)
            (self.work / name).write_bytes(b'tool')
            (self.work / name).chmod(0o755)
        for name in self.package.EXPECTED['rewritten_sha256']:
            (self.work / 'rewritten/local').mkdir(parents=True, exist_ok=True)
            (self.work / 'rewritten/local' / name).write_bytes(b'module')
        self.romfs = self.work / 'extracted/local/romfs'
        self.romfs.mkdir(parents=True)
        self.size = (1 << 30) + 1
        with open(self.romfs / 'romfs.bin', 'wb') as f:
            f.truncate(self.size)   # sparse
        (self.romfs / 'runtime-index.bin').write_bytes(b'index')

    def verify(self, **index):
        (self.romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': self.sha, 'romfs_size': self.size, **index}))
        with mock.patch.object(self.package, 'sha256', side_effect=lambda p: self.package.EXPECTED['rewritten_sha256'][Path(p).name]):
            return self.package.verify(self.work)

    def test_the_image_s_digest_is_its_index_s(self):
        self.assertEqual(self.verify()['romfs_sha256'], self.sha)
        with self.assertRaisesRegex(ValueError, 'not the size'):
            self.verify(romfs_size=self.size - 1)
        with self.assertRaisesRegex(ValueError, 'did not finish'):
            self.verify(status='fail')

    def test_the_image_goes_to_its_bundle(self):
        files = self.verify()
        stage, data = self.root / 'P5R.app.partial', self.work / 'build/data-bundles/GameData-1.0.2.bundle'
        with mock.patch.multiple(bundle, **{name: mock.DEFAULT for name in FAKE_BUNDLE}) as fake, \
                mock.patch.object(game_data, 'data_bundle', return_value=data) as made, \
                mock.patch.object(game_data, 'place') as placed:
            fake['source_commit'].return_value = None
            fake['bundle_info'].return_value = {}
            self.package.assemble(stage, files, None, None, self.work)
        targets = [str(c.args[1]) for c in fake['clone_file'].call_args_list]
        self.assertFalse([t for t in targets if t.endswith('romfs/romfs.bin')], 'the image is in the GameData bundle')
        for name in ('index.json', 'runtime-index.bin'):
            self.assertIn(str(stage / 'Contents/Resources/game/romfs' / name), targets)
        made.assert_called_once_with(self.romfs / 'romfs.bin', self.sha, self.work / 'build/data-bundles', '1.0.2',
                                     self.package.BUNDLE_ID, self.work / 'logs')
        placed.assert_called_once_with(data, stage, stage / 'Contents/Resources/game/romfs/romfs.bin')
        fake['sign'].assert_called_once_with(stage, self.package.BUNDLE_ID, deep=False)



class MakeApp(Temp):
    """The ports whose app make app assembles (Astral Chain, Pokémon Violet, Luigi's Mansion 3): make app no longer signs
    (SIGN=0: it would hash the loose image), its clone of the image gives way to the GameData bundle's link
    (game_data.carry, with the RomFS folder the data step verified), and only then build.py signs the app."""

    def step_app(self, game, image, **job):
        package = load(f'{game}_build_game_data', f'games/{game}/build.py')
        partial = self.root / 'Game.app.partial'
        work = self.root / f'{game}-work'
        order = mock.Mock()

        def make(job_, python, found, name, *targets, extra=()):
            order.make(*targets, *extra)
            for needed in ('Contents/Info.plist', 'Contents/MacOS/LM3', 'Contents/Resources/game/build/lm3-native', image):
                (partial / needed).parent.mkdir(parents=True, exist_ok=True)
                (partial / needed).write_bytes(b'x')

        @contextlib.contextmanager
        def staged(out):
            yield partial
        fields = dict(out=self.root / 'Game.app', work=work, game=self.root / 'game.nsp', keys=self.root / 'prod.keys',
                      update=self.root / 'update.nsp', tree=work / game)
        fields.update(job)
        with mock.patch.object(package, 'make', side_effect=make), mock.patch.object(package, 'record'), \
                mock.patch.object(bundle, 'staged', staged), mock.patch.object(bundle, 'register'), \
                mock.patch.object(bundle, 'sign', side_effect=lambda *a, **k: order.sign(*a, **k)), \
                mock.patch.object(game_data, 'carry', side_effect=lambda *a: order.carry(*a)), \
                mock.patch.object(package, 'say'):
            for name in ('app_icon', 'check_space_for_app'):
                if hasattr(package, name):
                    stack = mock.patch.object(package, name)
                    stack.start()
                    self.addCleanup(stack.stop)
            package.step_app(mock.Mock(**fields), 'python', {})
        steps = [c[0] for c in order.mock_calls]
        self.assertEqual(steps, ['make', 'carry', 'sign'], 'the image is carried before the app is signed')
        self.assertIn('SIGN=0', order.mock_calls[0].args, 'make app does not sign (it would hash the loose image)')
        order.sign.assert_called_once_with(partial, package.BUNDLE_ID, deep=False)
        return package, partial, work, order.carry.call_args.args

    def test_astral_chain(self):
        image = 'Contents/Resources/work/extracted/v101/romfs/romfs.bin'
        package, partial, work, args = self.step_app('alc', image)
        self.assertEqual(args, (partial, work / 'extracted/v101/romfs', partial / image, package.SHOWN, package.BUNDLE_ID,
                                work, package.EXPECTED['romfs']))

    def test_pokemon_violet(self):
        image = 'Contents/Resources/game/extracted/v400/romfs/romfs.bin'
        package, partial, work, args = self.step_app('pokesv', image)
        self.assertEqual(args, (partial, work / 'extracted/v400/romfs', partial / image, package.SHOWN, package.BUNDLE_ID,
                                work, package.EXPECTED['romfs']))

    def test_luigis_mansion_3(self):
        image = 'Contents/Resources/game/extracted/v140/romfs/romfs.bin'
        package, partial, work, args = self.step_app('lm3', image, shown='1.4.0')
        self.assertEqual(args, (partial, work / 'lm3/extracted/v140/romfs', partial / image, '1.4.0', package.BUNDLE_ID,
                                work), 'no pin: the SHA-256 its index names, built into the runtime')

    def test_arceus(self):
        image = 'Contents/Resources/Work/extracted/v1101/romfs/romfs.bin'
        package, partial, work, args = self.step_app('pla', image)
        self.assertEqual(args, (partial, work / 'extracted/v1101/romfs', partial / image, package.SHOWN, package.BUNDLE_ID,
                                work, package.EXPECTED['romfs']), 'signed once, without --deep (two --deep passes before)')

    def test_xenoblade_3(self):
        package = load('xc3_build_game_data', 'games/xc3/build.py')
        out, work, logs = self.root / 'Xenoblade Chronicles 3.app', self.root / 'xc3-work', self.root / 'logs'
        partial = out.with_name(out.name + '.partial')
        image = 'Contents/Resources/game/extracted/v221/romfs/romfs.bin'
        order = mock.Mock()

        def run(cmd, log, *args, **kwargs):
            order.run(*map(str, cmd))
            if cmd[:2] == ['make', 'app']:
                for needed in ('Contents/Info.plist', image):
                    (partial / needed).parent.mkdir(parents=True, exist_ok=True)
                    (partial / needed).write_bytes(b'x')

        @contextlib.contextmanager
        def staged(target):   # the installed folder kept: bundle.install_app (tests/test_port_app.py)
            order.staged(target)
            yield partial
        with mock.patch.object(package, 'run', side_effect=run), mock.patch.object(package, 'make_args', return_value=[]), \
                mock.patch.object(package, 'build_info', return_value={}), mock.patch.object(package, 'record_work_folder'), \
                mock.patch.object(package, 'say'), mock.patch.object(package, 'DATA', self.root / 'no-mods'), \
                mock.patch.object(game_data, 'carry', side_effect=lambda *a, **k: order.carry(*a, **k)), \
                mock.patch.object(bundle, 'staged', staged), \
                mock.patch.object(bundle, 'sign', side_effect=lambda *a, **k: order.sign(*a, **k)), \
                mock.patch.object(bundle, 'verify_signature', side_effect=lambda *a: order.verify(*a)):
            package.step_app('python', work, 'v221', None, None, out, logs, {})
        steps = [c[0] for c in order.mock_calls]
        self.assertEqual(steps, ['run', 'staged', 'run', 'carry', 'sign', 'verify'])
        order.staged.assert_called_once_with(out)
        self.assertEqual(order.mock_calls[2].args[:2], ('make', 'app'))
        self.assertIn('SIGN=0', order.mock_calls[2].args, 'make app does not sign (it would hash the loose image)')
        pin = package.expected('v221')
        order.carry.assert_called_once_with(partial, work / 'extracted/v221/romfs', partial / image, pin['display_version'],
                                            'org.macnativegames.xc3', work, pin['romfs'], logs=logs)
        order.sign.assert_called_once_with(partial, 'org.macnativegames.xc3', deep=False)

    def test_make_app_signs_only_when_asked(self):
        for game in ('alc', 'pokesv', 'lm3', 'xc3', 'ot0'):
            with self.subTest(game=game):
                text = (ROOT / f'games/{game}/Makefile').read_text()
                self.assertIn('SIGN ?= 1', text)
                signing = [line for line in text.splitlines() if 'codesign --force' in line]
                self.assertTrue(signing and all('if [ "$(SIGN)" = "1" ]' in line for line in signing), signing)



class OctopathTraveler0(Temp):
    """games/ot0/scripts/build_ot0.py: the merged image is checked against its pin with the digest record (read once while
    it is the same file, as Tears of the Kingdom's packaging; every build read it whole), make app leaves the signing
    (SIGN=0), the image goes to its GameData bundle, the app is signed after it, and an unfinished app is removed."""

    def setUp(self):
        super().setUp()
        self.build = load('ot0_build_game_data', 'games/ot0/scripts/build_ot0.py')
        say = mock.patch.object(self.build, 'say')
        say.start()
        self.addCleanup(say.stop)
        self.pin = {'display_version': '1.0.5', 'romfs': {'size': len(DATA), 'sha256': self.sha}}
        expected = mock.patch.object(self.build.versions, 'expected', return_value=self.pin)
        expected.start()
        self.addCleanup(expected.stop)

    def test_the_image_is_read_once_while_it_is_the_same_file(self):
        from tools.port_app.digests import Digests
        romfs = self.image.parent
        (romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': self.sha, 'romfs_size': len(DATA)}))
        record = self.root / 'verified-inputs.json'
        first = Digests(record)
        self.assertTrue(self.build.romfs_matches(romfs, 'v105', first))
        self.assertEqual(first.read_again(), 1)
        first.save()
        again = Digests(record)
        self.assertTrue(self.build.romfs_matches(romfs, 'v105', again))
        self.assertEqual(again.read_again(), 0, 'the unchanged image is not read again')
        self.image.write_bytes(DATA[::-1])   # another image of the same size
        self.assertFalse(self.build.romfs_matches(romfs, 'v105', Digests(record)))

    def main(self, carry=None):
        files = [self.root / name for name in ('game.xci', 'update.nsp', 'prod.keys')]
        for f in files:
            f.write_bytes(b'x')
        out, work = self.root / 'out', self.root / 'ot0-work'
        app = out / 'Octopath Traveler 0.app'
        order = mock.Mock()

        def run(cmd, log, env=None):
            order.run(*map(str, cmd))
            if 'app' in cmd:
                (app / 'Contents').mkdir(parents=True)
        with mock.patch.multiple(self.build, check_setup=mock.DEFAULT, environment=mock.DEFAULT, data=mock.DEFAULT,
                                 rewrite=mock.DEFAULT, make_path=mock.DEFAULT, code=mock.DEFAULT) as fake, \
                mock.patch.object(self.build, 'run', side_effect=run), \
                mock.patch.object(game_data, 'carry', side_effect=carry or (lambda *a: order.carry(*a))), \
                mock.patch.object(bundle, 'sign', side_effect=lambda *a, **k: order.sign(*a, **k)):
            fake['code'].return_value = 'v105'
            fake['make_path'].return_value = work
            self.build.main(['--game', str(files[0]), '--update', str(files[1]), '-k', str(files[2]), '--work', str(work),
                             '--out', str(out)])
        return app, work, order

    def test_the_image_goes_to_its_bundle_before_the_app_is_signed(self):
        app, work, order = self.main()
        steps = [c[0] for c in order.mock_calls]
        self.assertEqual(steps, ['run', 'run', 'run', 'carry', 'sign'])
        self.assertIn('SIGN=0', order.mock_calls[2].args, 'make app does not sign (it would hash the loose image)')
        self.assertEqual(order.carry.call_args.args, (app, work / 'extracted/v105/romfs',
                                                      app / 'Contents/Resources/game/extracted/v105/romfs/romfs.bin', '1.0.5',
                                                      'org.macnativegames.ot0', work, self.pin['romfs']))
        order.sign.assert_called_once_with(app, 'org.macnativegames.ot0', deep=False)

    def test_an_app_left_unfinished_is_removed(self):
        def carry(*args):
            raise ValueError('the RomFS is not the pinned one')
        with self.assertRaisesRegex(self.build.BuildError, 'unfinished app was removed'):
            self.main(carry)
        self.assertFalse((self.root / 'out/Octopath Traveler 0.app').exists())



class Ori(Temp):
    """games/ori/scripts/build_ori.py: the app takes the RomFS folder but its image, which goes to its GameData bundle (with
    the tools of the checkout --record-repo names: the script runs in a copy in the work folder), and its launcher keeps
    the runtime's RomFS proof in the player's data folder, not beside the image inside the signed app."""

    def test_the_image_goes_to_its_bundle_and_the_proof_out_of_the_app(self):
        build = load('ori_build_game_data', 'games/ori/scripts/build_ori.py')
        ori = self.root / 'ori'
        for part in build.APP_PARTS:
            (ori / part).parent.mkdir(parents=True, exist_ok=True)
            (ori / part).write_bytes(b'x') if '.' in Path(part).name or part.startswith('build/') else (ori / part).mkdir()
        for name in ('romfs.bin', 'index.json', 'runtime-index.bin'):
            (ori / build.ROMFS / name).write_bytes(b'x')
        app = self.root / 'Ori.app.partial'
        ported = mock.Mock()

        def clone(src, dst):
            Path(dst).parent.mkdir(parents=True, exist_ok=True)
            shutil.copytree(src, dst) if Path(src).is_dir() else shutil.copy(src, dst)
        with mock.patch.object(build, 'ORI', ori), mock.patch.object(build, 'DATA', self.root / 'no-data'), \
                mock.patch.object(build, 'clone', side_effect=clone), mock.patch.object(build, 'say'), \
                mock.patch.object(build, 'port_app', return_value=ported) as found, \
                mock.patch.object(build.subprocess, 'run') as signed:
            build.make_app(app, self.root / 'no-icon.icns', '1.0.1', (self.root / 'checkout', None, None))
        found.assert_called_once_with(self.root / 'checkout')
        game = app / 'Contents/Resources/game'
        self.assertFalse((game / build.ROMFS / 'romfs.bin').exists(), 'the image is not cloned into the app')
        self.assertEqual(sorted(p.name for p in (game / build.ROMFS).iterdir()), ['index.json', 'runtime-index.bin'])
        ported.carry.assert_called_once_with(app, ori / build.ROMFS, game / build.ROMFS / 'romfs.bin', '1.0.1',
                                             build.BUNDLE_ID, ori, logs=ori / 'build/logs')
        self.assertEqual(signed.call_args.args[0][0], 'codesign', 'signed after the image is carried')
        self.assertNotIn('--deep', signed.call_args.args[0])
        script = (app / 'Contents/MacOS/game').read_text()
        self.assertIn('TOTK_ROMFS_PROOF_DIR="$HOME/Library/Application Support/MacNativeGames/Ori"', script)

    def test_the_tools_come_from_the_checkout_it_is_given(self):
        build = load('ori_build_tools', 'games/ori/scripts/build_ori.py')
        self.assertIs(build.port_app(ROOT), game_data)
        with mock.patch.object(build, 'ORI', self.root / 'copy/ori'):   # a copy outside a checkout, none named
            with self.assertRaisesRegex(build.BuildError, 'no tools/port_app'):
                build.port_app(None)



class KeepsTheFolder(Temp):
    """games/ot0/build.py and games/ori/build.py put the new app in place as Tears of the Kingdom's is
    (bundle.install_app): the installed .app folder stays and so do its unchanged files (a GameData bundle's image keeps
    its inode); the old put_in_place renamed a new folder in."""

    def signed_app(self, name):
        app = self.app(name)
        (app / 'Contents/Resources').mkdir(parents=True)
        (app / 'Contents/Resources/data.bin').write_bytes(DATA)
        subprocess.run(['codesign', '--force', '--sign', '-', str(app)], check=True, capture_output=True)  # nested: not the app
        return app

    def test_a_rebuild_keeps_the_folder_and_its_unchanged_files(self):
        for game in ('ot0', 'ori'):
            with self.subTest(game=game):
                build = load(f'{game}_build_keeps_folder', f'games/{game}/build.py')
                out = self.root / f'{game}/Game.app'
                out.parent.mkdir()
                with mock.patch('builtins.print'), mock.patch.object(bundle, 'remove_in_background'):
                    build.put_in_place(self.signed_app(f'{game}/first/Game.app'), out)
                    folder, data = os.stat(out).st_ino, os.stat(out / 'Contents/Resources/data.bin').st_ino
                    build.put_in_place(self.signed_app(f'{game}/second/Game.app'), out)
                self.assertEqual(os.stat(out).st_ino, folder, 'the installed .app folder stays')
                self.assertEqual(os.stat(out / 'Contents/Resources/data.bin').st_ino, data, 'an unchanged file is kept')
                self.assertEqual(verify(out).returncode, 0)


if __name__ == '__main__':
    unittest.main()
