"""An app carries each pack of its add-on content in a signed bundle of its own, as it carries its RomFS image
(build_app.data_bundle), and an express update keeps the installed ones.

Breath of the Wild NS2's upgrade pack (9.9 GB; the game cannot run without it) and expansion pass (1.4 GB) lay loose in
Contents/Resources until 2026-12-23. The app's signature reads every loose file, so each express update signed for 132 to
142 s (Breath of the Wild 1.9: 1 s), and each made new copies of them, so the game hashed the 11 GB again at its next start
(games/totk/runtime/aoc_romfs.c verify_image records the file's inode and times).

A few bytes stand in for the images; codesign is the real one, and update_runtime.main runs as it is, with the steps that
need a game replaced."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build_app  # noqa: E402
import update_runtime  # noqa: E402

WITH_PACKS = sorted(v for v, pins in build_app.VERSIONS.items() if pins.get('aoc'))


def game_of(version):
    return 'botw' if version.startswith('botw') else version


def pack_bytes(pack):
    return f'the image of add-on pack {pack}'.encode() * 100


def identity(path):
    """What aoc_romfs.c proof_for records of an image it has hashed."""
    s = os.stat(path)
    return s.st_ino, s.st_size, s.st_mtime_ns, s.st_ctime_ns


def read_by_the_seal(app):
    """The images among the files the app's own signature read (links and nested bundles are recorded, not read)."""
    files = plistlib.loads((app / 'Contents/_CodeSignature/CodeResources').read_bytes())['files2']
    return sorted(name for name, entry in files.items()
                  if name.endswith('romfs.bin') and not (isinstance(entry, dict) and ('symlink' in entry or 'cdhash' in entry)))


class Temp(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.tree, self.logs, self.app = self.root / 'work/totk', self.root / 'logs', self.root / 'Game.app'
        self.said = []
        real = build_app.run
        self.signed = []

        def run(cmd, log, **kw):
            if '--sign' in cmd:
                self.signed.append(Path(cmd[-1]).name)
            return real(cmd, log, **kw)
        for patch in (mock.patch.object(build_app, 'run', side_effect=run), mock.patch.object(build_app, 'say', side_effect=self.said.append),
                      mock.patch.object(update_runtime, 'say', side_effect=self.said.append),
                      mock.patch.object(build_app, 'remove_in_background', side_effect=shutil.rmtree)):
            patch.start()
            self.addCleanup(patch.stop)

    def image(self, version, pack=None, app=None):
        """The place of an image in the work folder, or in an app."""
        base = app / 'Contents/Resources/totk' if app else self.tree
        return base / f'extracted/{version}' / (f'aoc/{pack}' if pack else 'romfs') / 'romfs.bin'

    def extracted(self, version, packs):
        """The work folder with the game's image and its add-on packs, as the import leaves them."""
        for pack in (None, *packs):
            image = self.image(version, pack)
            image.parent.mkdir(parents=True)
            data = pack_bytes(pack)
            image.write_bytes(data)
            (image.parent / 'runtime-index.bin').write_bytes(b'index')
            (image.parent / 'index.json').write_text(json.dumps(
                {'status': 'pass', 'romfs_sha256': hashlib.sha256(data).hexdigest(), 'romfs_size': len(data)}))

    def executable(self, app, game):
        target = app / 'Contents/MacOS' / build_app.APPS[game][2]
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy('/usr/bin/true', target)

    def step_app(self, version):
        """build_app.step_app, with the steps that need the game's code or shaders left out."""
        game = game_of(version)
        nothing = {name: mock.DEFAULT for name in ('place_seed', 'place_game_data', 'mac_pipelines', 'write_main_build_id',
                                                   'write_rewritten_words')}
        with mock.patch.multiple(build_app, **nothing), mock.patch.object(build_app, 'app_modules', return_value=[]), \
                mock.patch.object(build_app, 'place_runtime', side_effect=lambda tree, app, *a, **k: self.executable(app, game)), \
                mock.patch.object(build_app, 'wait_until_closed'):
            for left in build_app.step_app(self.tree, self.app, self.logs, version=version, game=game) or []:
                shutil.rmtree(left)

    def check_packs(self, version, packs):
        """Each pack is opened at its usual place, through a link that goes wherever the app goes, and the app's own
        signature read none of the images."""
        for pack in packs:
            link = self.image(version, pack, self.app)
            self.assertTrue(link.is_symlink(), f'pack {pack} lies loose in the app')
            self.assertFalse(os.path.isabs(os.readlink(link)))
            self.assertEqual(link.resolve().relative_to(self.app.resolve()).parts[:2], ('Contents', 'Helpers'))
            self.assertEqual(link.read_bytes(), pack_bytes(pack))
            self.assertEqual((link.parent / 'runtime-index.bin').read_bytes(), b'index')
        self.assertEqual(read_by_the_seal(self.app), [])
        self.assertIsNone(build_app.seal_problem(self.app))


class NewApp(Temp):
    def test_every_version_with_add_ons_carries_them_in_bundles(self):
        self.assertIn('bw2', WITH_PACKS)
        for version in WITH_PACKS:
            with self.subTest(version=version):
                packs = sorted(build_app.VERSIONS[version]['aoc'])
                self.extracted(version, packs)
                self.step_app(version)
                self.check_packs(version, packs)
                info = plistlib.loads((self.app / 'Contents/Info.plist').read_bytes())
                self.assertEqual('NSBluetoothAlwaysUsageDescription' in info, game_of(version) in ('botw', 'bw2'))
                shutil.rmtree(self.app)
                shutil.rmtree(self.tree)

    def test_a_pack_the_player_has_not_is_left_out(self):
        self.extracted('botw190', ['2'])
        self.step_app('botw190')
        self.check_packs('botw190', ['2'])
        self.assertFalse(self.image('botw190', '1', self.app).parent.exists())

    def test_the_bundle_of_a_pack_no_longer_given_goes(self):
        """The import takes its files out of the work folder; its signed bundle there would hold as much (up to 9.9 GB) on."""
        for version in ('botw160', 'botw190'):   # one work folder, both versions
            self.extracted(version, ['1', '2'])
            self.step_app(version)
        shutil.rmtree(self.image('botw190', '2').parent)
        self.signed.clear()
        self.step_app('botw190')
        self.check_packs('botw190', ['1'])
        self.assertEqual(sorted(p.name for p in (self.tree / 'build/data-bundles').iterdir()), sorted(
            f'GameData-{name}.bundle{record}' for record in ('', '.json')
            for name in ('botw160', 'botw160-aoc1', 'botw160-aoc2', 'botw190', 'botw190-aoc1')))
        self.assertEqual(self.signed, ['Game.app.partial'])

    def test_a_second_build_signs_no_image_and_keeps_the_installed_ones(self):
        packs = sorted(build_app.VERSIONS['bw2']['aoc'])
        self.extracted('bw2', packs)
        self.step_app('bw2')
        images = [self.image('bw2', p, self.app).resolve() for p in (None, *packs)]
        before = [identity(p) for p in images]
        self.assertEqual(len(self.signed), len(images) + 1, self.signed)   # each image's bundle, and the app
        self.signed.clear()
        self.step_app('bw2')
        self.assertEqual(self.signed, ['Game.app.partial'])
        self.assertEqual([identity(p) for p in images], before)   # so the game need not hash them again
        self.check_packs('bw2', packs)

    def test_a_pack_extracted_again_is_signed_again(self):
        self.extracted('dkb', ['1'])
        self.step_app('dkb')
        self.signed.clear()
        image = self.image('dkb', '1')
        image.unlink()
        image.write_bytes(b'another pack')
        (image.parent / 'index.json').write_text(json.dumps({'romfs_sha256': hashlib.sha256(b'another pack').hexdigest()}))
        self.step_app('dkb')
        self.assertEqual(len(self.signed), 2, self.signed)   # the pack and the app, not the game's image
        self.assertEqual(self.image('dkb', '1', self.app).read_bytes(), b'another pack')


class Update(Temp):
    """update_runtime.main on an installed Breath of the Wild NS2 packed before 2026-12-23."""
    PACKS = ['1', '2', '3']

    def setUp(self):
        super().setUp()
        self.extracted('bw2', self.PACKS)
        self.step_app('bw2')
        for pack in self.PACKS:   # as an app of before: the images loose, in no bundle
            loose = self.image('bw2', pack, self.app)
            loose.unlink()
            loose.write_bytes(pack_bytes(pack))
        for bundle in (self.app / 'Contents/Helpers').glob('*-aoc*'):
            shutil.rmtree(bundle)
        build_app.sign_app(self.app, self.logs)
        self.assertEqual(len(read_by_the_seal(self.app)), 3)
        self.signed.clear()
        shutil.rmtree(self.tree)   # an update needs no pack in the work folder

    def update(self, problem=None):
        """update_runtime.main with the steps that build something or need the game's files left out. problem: what the
        launcher says when it is asked at the end (tools/first_start.py)."""
        off = {name: mock.DEFAULT for name in (
            'check_game_data', 'check_rewriter', 'prepare_ns2_overlays', 'check_work_files', 'renew_open_fonts',
            'replace_native_5k', 'place_ns2_overlays', 'migrate_shader_data', 'record_commit', 'probe_runtime')}
        build_off = {name: mock.DEFAULT for name in (
            'prerequisites', 'make_runtime', 'build_spirv_cross', 'check_translator', 'write_main_build_id',
            'write_rewritten_words', 'place_runtime', 'mac_pipelines', 'wait_until_closed', 'step_warm_metal')}
        (self.tree / 'build').mkdir(parents=True, exist_ok=True)
        data = self.app.resolve() / 'Contents/Resources/totk/build/game-data/bw2'
        with mock.patch.multiple(update_runtime, **off) as ours, mock.patch.multiple(build_app, **build_off), \
                mock.patch.object(build_app, 'prepare_work', return_value=self.tree), \
                mock.patch.object(build_app, 'metal_compiler', return_value=None), \
                mock.patch.object(build_app, 'register_app'), \
                mock.patch.object(build_app.first_start, 'ask_launcher', return_value=problem), \
                mock.patch.object(update_runtime, 'standalone_game', return_value=None), \
                mock.patch.object(update_runtime, 'app_identity', return_value=('bw2', 'bw2')), \
                mock.patch.object(update_runtime, 'check_seed_chain', return_value=False), \
                mock.patch.object(update_runtime, 'game_data', return_value=data), \
                mock.patch.object(update_runtime, 'rewriter_sha256', return_value='0'), \
                mock.patch.object(update_runtime, 'prepare_native_5k', return_value=('keep', None)), \
                mock.patch.object(update_runtime, 'check_overlays', return_value=[]), \
                mock.patch.object(update_runtime, 'newest_shader_list', return_value=(None, '')), \
                mock.patch.object(update_runtime, 'corpus_adds_shaders', return_value=False), \
                mock.patch.object(update_runtime, 'missing_shader_libs', return_value=0), \
                contextlib.redirect_stdout(io.StringIO()):
            ours['prepare_ns2_overlays'].return_value = []
            update_runtime.main([str(self.app), '--work', str(self.root / 'work')])

    def test_the_first_update_moves_the_loose_packs_into_bundles_and_the_next_reads_none(self):
        self.update()
        self.check_packs('bw2', self.PACKS)
        self.assertEqual(len(self.signed), 4, self.signed)   # three packs and the app
        self.assertTrue(any('add-on' in line and 'once' in line for line in self.said), self.said)
        images = [self.image('bw2', p, self.app).resolve() for p in (None, *self.PACKS)]
        before = [identity(p) for p in images]
        self.signed.clear()
        self.update()
        self.assertEqual(self.signed, ['Game.app.partial'])   # the app alone, which records the bundles' signatures
        self.assertEqual([identity(p) for p in images], before)   # so the game need not hash them again
        self.check_packs('bw2', self.PACKS)

    def test_an_update_that_does_not_start_leaves_the_app_as_it_was(self):
        for before, loose in (('images loose, as before', True), ('images in bundles', False)):
            with self.subTest(before):
                if not loose:
                    self.update()
                images = [self.image('bw2', p, self.app) for p in (None, *self.PACKS)]
                was = [identity(p) for p in images]
                seal = (self.app / 'Contents/_CodeSignature/CodeResources').read_bytes()
                with self.assertRaisesRegex(build_app.BuildError, 'does not start.*the previous app was put back'):
                    self.update(problem='it said no')
                self.assertEqual([p.is_symlink() for p in images], [True, *[not loose] * 3])
                self.assertEqual([identity(p) for p in images], was)
                self.assertEqual((self.app / 'Contents/_CodeSignature/CodeResources').read_bytes(), seal)
                self.assertIsNone(build_app.seal_problem(self.app))

    def test_a_disk_that_cannot_clone(self):
        """HFS+ and other disks: the update copies the app file by file, and its links have to stay links. A link to an
        image was copied as another whole image, and a link to a folder (the startup shaders') was left out."""
        shaders = self.app / 'Contents/Resources/totk/build/shader-seed'
        folder = self.app / 'Contents/Helpers/ShaderData-bw2.bundle/Contents/Resources/shader-seed'
        folder.mkdir(parents=True)
        (folder / 'a.metal').write_text('// a')
        shaders.parent.mkdir(parents=True, exist_ok=True)
        shaders.symlink_to(os.path.relpath(folder, shaders.parent))
        (folder.parents[1] / 'Info.plist').write_bytes(plistlib.dumps(dict(CFBundleIdentifier='t.shaders', CFBundlePackageType='BNDL')))
        build_app.run(['codesign', '--force', '--sign', '-', folder.parents[2]], self.logs / 'sign.log')   # nested: not the app
        build_app.sign_app(self.app, self.logs)
        with mock.patch.object(build_app, 'clonefile', return_value=False):
            for _ in range(2):
                self.signed.clear()
                self.update()
                self.check_packs('bw2', self.PACKS)
                self.assertTrue(self.image('bw2', None, self.app).is_symlink())
                self.assertTrue(shaders.is_symlink())
                self.assertEqual((shaders / 'a.metal').read_text(), '// a')
        self.assertEqual(self.signed, ['Game.app.partial'])


if __name__ == '__main__':
    unittest.main()
