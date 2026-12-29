"""update_runtime.py check_overlays (after PR #1222): a picture-size RomFS overlay made by another
make_output_res_overlay.py than this repository's is named, since only a full rebuild renews it (#1182).
prepare_ns2_overlays / place_ns2_overlays (2026-12-11): a Switch 2 app's larger-canvas heap overlays are made again by
an express update, as its build makes them (build_app.NS2_OUTPUT_OVERLAYS), so an app packed before Tears of the
Kingdom NS2's resolution setting gets its 4K canvas without a full rebuild."""
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import update_runtime  # noqa: E402


class Overlays(unittest.TestCase):
    def setUp(self):
        self.res = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.res)
        self.want = update_runtime.sha256(ROOT / 'games/totk/scripts/make_output_res_overlay.py')

    def overlay(self, size, record):
        folder = self.res / 'extracted/v143/romfs-patches-out' / size
        folder.mkdir(parents=True)
        (folder / 'overlay.json').write_text(record if isinstance(record, str) else json.dumps(record))

    def test_this_repositorys_script_needs_no_rebuild(self):
        self.overlay('1920x1080', {'script': 'make_output_res_overlay.py', 'script_sha256': self.want})
        self.assertEqual(update_runtime.check_overlays(self.res, 'v143'), [])

    def test_another_script_or_a_broken_record_is_named(self):
        self.overlay('1920x1080', {'script_sha256': self.want})
        self.overlay('2560x1440', {'script_sha256': '0' * 64})
        self.overlay('3840x2160', '{not json')
        self.assertEqual(update_runtime.check_overlays(self.res, 'v143'), ['2560x1440', '3840x2160'])

    def test_no_overlays(self):
        self.assertEqual(update_runtime.check_overlays(self.res, 'botw190'), [])



class Ns2Overlays(unittest.TestCase):
    """The NS2 Edition's 3840x2160 heap overlay, made from the work folder's RomFS once it is the app's (the SHA-256 and
    size the game data folder names); a work folder of another RomFS leaves the app as it is (its own heaps: 2K)."""
    ROMFS_SHA256 = 'ab' * 32

    def setUp(self):
        base = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, base)
        self.res, self.tree, self.data, self.logs = base / 'app', base / 'work/totk', base / 'data', base / 'logs'
        for folder in (self.res, self.data, self.logs):
            folder.mkdir(parents=True)
        romfs = self.tree / 'extracted/tk2/romfs'
        romfs.mkdir(parents=True)
        (romfs / 'romfs.bin').write_bytes(b'r' * 64)
        self.index(self.ROMFS_SHA256)
        (self.data / 'romfs-config.txt').write_text(f'ROMFS_IMAGE_SIZE 64\nROMFS_IMAGE_SHA256 {self.ROMFS_SHA256}\n')
        self.script_sha256 = update_runtime.sha256(ROOT / 'games/totk/scripts/make_output_res_overlay.py')
        self.runs, self.said = [], mock.Mock()
        for name, value in (('run', self.fake_run), ('say', self.said)):
            patcher = mock.patch.object(update_runtime, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def index(self, digest):
        (self.tree / 'extracted/tk2/romfs/index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': digest}))

    def fake_run(self, command, log, cwd=None, env=None):
        """make_output_res_overlay.py <size> --version <v>, as it writes its folder in the work tree."""
        self.runs.append([str(part) for part in command[1:]])
        size, version = command[2], command[4]
        folder = Path(cwd) / f'extracted/{version}/romfs-patches-out' / size
        folder.mkdir(parents=True, exist_ok=True)
        (folder / 'manifest.tsv').write_text(f'# {size}\n')
        (folder / 'overlay.json').write_text(json.dumps({'script_sha256': self.script_sha256}))

    def app_overlay(self, size, script_sha256):
        folder = self.res / 'extracted/tk2/romfs-patches-out' / size
        folder.mkdir(parents=True)
        (folder / 'manifest.tsv').write_text('# the app\'s\n')
        (folder / 'overlay.json').write_text(json.dumps({'script_sha256': script_sha256}))

    def prepare(self, version='tk2'):
        return update_runtime.prepare_ns2_overlays(self.tree, self.data, self.res, version, self.logs, {})

    def test_an_app_without_the_4k_overlay_gets_it(self):
        made = self.prepare()
        self.assertEqual(self.runs, [['scripts/make_output_res_overlay.py', '3840x2160', '--version', 'tk2']])
        self.assertEqual(made, [self.tree / 'extracted/tk2/romfs-patches-out/3840x2160'])
        update_runtime.place_ns2_overlays(self.res, 'tk2', made)
        self.assertEqual((self.res / 'extracted/tk2/romfs-patches-out/3840x2160/manifest.tsv').read_text(), '# 3840x2160\n')

    def test_an_overlay_of_this_script_is_kept(self):
        self.app_overlay('3840x2160', self.script_sha256)
        self.assertEqual(self.prepare(), [])
        self.assertEqual(self.runs, [])

    def test_an_overlay_of_another_script_is_made_again(self):
        self.app_overlay('3840x2160', '0' * 64)
        made = self.prepare()
        self.assertEqual(len(self.runs), 1)
        update_runtime.place_ns2_overlays(self.res, 'tk2', made)
        record = json.loads((self.res / 'extracted/tk2/romfs-patches-out/3840x2160/overlay.json').read_text())
        self.assertEqual(record['script_sha256'], self.script_sha256)

    def test_a_work_folder_of_another_romfs_leaves_the_app(self):
        self.index('cd' * 32)
        self.assertEqual(self.prepare(), [])
        self.assertEqual(self.runs, [])
        self.assertIn('not made', ' '.join(str(call) for call in self.said.call_args_list))

    def test_games_without_larger_canvases_make_none(self):
        self.assertEqual(self.prepare('pkp'), [])
        self.assertEqual(self.runs, [])

    def test_the_build_and_the_update_make_the_same_sizes(self):
        self.assertEqual(update_runtime.build_app.NS2_OUTPUT_OVERLAYS['tk2'], ('3840x2160',))
        self.assertEqual(update_runtime.build_app.NS2_OUTPUT_OVERLAYS['dkb'], ('2560x1440', '3840x2160'))
        source = (ROOT / 'build_app.py').read_text()
        self.assertIn("sizes = NS2_OUTPUT_OVERLAYS.get(v, ())", source)
        self.assertIn("for size in sizes:", source)

    def test_native_5k_of_the_edition_is_the_builds_choice(self):
        """tk2's 5120x2880 overlay is controlled by native-5k (not unconditional NS2_OUTPUT_OVERLAYS, which stays 4K):
        full builds remove any earlier 5K overlay first and add 5120x2880 only when native 5K is enabled, while
        update_runtime.py manages 5120x2880 separately via prepare_native_5k / replace_native_5k."""
        source = (ROOT / 'build_app.py').read_text()
        block = source[source.index("    sizes = NS2_OUTPUT_OVERLAYS.get(v, ())"):source.index("    for size in sizes:")]
        for text in ("if v == 'tk2':", 'remove_large_output_overlays(tree, v)', 'native_5k_enabled(args.platform, v, args.native_5k)',
                     "sizes += ('5120x2880',)", "elif args.native_5k and v != 'bw2':"):
            self.assertIn(text, block)
        self.assertLess(block.index('remove_large_output_overlays'), block.index("sizes += ('5120x2880',)"))
        self.assertNotIn('5120x2880', update_runtime.build_app.NS2_OUTPUT_OVERLAYS['tk2'])


class Ns2RomfsPatches(unittest.TestCase):
    """The NS2 Edition's default romfs-patches (quick-menu capture timing on Common.Product.140.Nin_Ounce_NVN2.blarc.zs
    and DmF_SY_GameOver.bfevfl.zs), added by an express update when an older app lacks them without overwriting an
    existing or custom --aspect romfs-patches folder."""
    ROMFS_SHA256 = 'ef' * 32

    def setUp(self):
        base = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, base)
        self.res, self.tree, self.data, self.logs = base / 'app', base / 'work/totk', base / 'data', base / 'logs'
        for folder in (self.res, self.data, self.logs):
            folder.mkdir(parents=True)
        romfs = self.tree / 'extracted/tk2/romfs'
        romfs.mkdir(parents=True)
        (romfs / 'romfs.bin').write_bytes(b'r' * 64)
        self.index(self.ROMFS_SHA256)
        (self.data / 'romfs-config.txt').write_text(f'ROMFS_IMAGE_SIZE 64\nROMFS_IMAGE_SHA256 {self.ROMFS_SHA256}\n')
        self.runs, self.said = [], mock.Mock()
        for name, value in (('run', self.fake_run), ('say', self.said)):
            patcher = mock.patch.object(update_runtime, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def index(self, digest):
        (self.tree / 'extracted/tk2/romfs/index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': digest}))

    def fake_run(self, command, log, cwd=None, env=None):
        self.runs.append([str(part) for part in command[1:]])
        version = command[3]
        folder = Path(cwd) / f'extracted/{version}/romfs-patches'
        folder.mkdir(parents=True, exist_ok=True)
        (folder / 'manifest.tsv').write_text(f'# {version}\n')

    def prepare(self, version='tk2'):
        return update_runtime.prepare_ns2_romfs_patches(self.tree, self.data, self.res, version, self.logs, {})

    def test_an_app_without_romfs_patches_gets_them(self):
        made = self.prepare()
        self.assertEqual(self.runs, [['scripts/make_romfs_patches.py', '--version', 'tk2']])
        self.assertEqual(made, self.tree / 'extracted/tk2/romfs-patches')
        update_runtime.place_ns2_romfs_patches(self.res, 'tk2', made)
        self.assertEqual((self.res / 'extracted/tk2/romfs-patches/manifest.tsv').read_text(), '# tk2\n')

    def test_existing_or_custom_aspect_romfs_patches_are_kept(self):
        folder = self.res / 'extracted/tk2/romfs-patches'
        folder.mkdir(parents=True)
        (folder / 'manifest.tsv').write_text('# custom aspect\n')
        self.assertIsNone(self.prepare())
        self.assertEqual(self.runs, [])

    def test_a_work_folder_of_another_romfs_leaves_the_app(self):
        self.index('cd' * 32)
        self.assertIsNone(self.prepare())
        self.assertEqual(self.runs, [])
        self.assertIn('not made', ' '.join(str(call) for call in self.said.call_args_list))

    def test_other_ns2_games_are_left_alone(self):
        for version in ('bw2', 'dkb', 'pkp', 'splr'):
            self.assertIsNone(self.prepare(version))
        self.assertEqual(self.runs, [])

    def test_build_app_makes_tk2_romfs_patches(self):
        self.assertEqual(update_runtime.build_app.NS2_ROMFS_PATCHES, ('tk2',))
        source = (ROOT / 'build_app.py').read_text()
        self.assertIn("if v in NS2_ROMFS_PATCHES:", source)
        self.assertIn("run([py, 'scripts/make_romfs_patches.py', '--version', v]", source)


if __name__ == '__main__':
    unittest.main()
