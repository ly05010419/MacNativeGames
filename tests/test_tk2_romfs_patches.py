"""Tears of the Kingdom NS2 (tk2) RomFS patches: Common.Product.140.Nin_Ounce_NVN2.blarc.zs archive routing,
quick-menu capture patching, build_app.mergeable_overlays, and make_mod_manifest build-patch merging on synthetic
archives (no game content in the repository)."""
import hashlib
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
sys.path.insert(0, str(ROOT / 'tests'))

import build_app  # noqa: E402
import make_mod_manifest  # noqa: E402
import make_romfs_patches  # noqa: E402
from test_mod_manifest import CAPTURE, bflan, fake_romfs, run as run_mod_manifest, sarc  # noqa: E402

HAS_ZSTD = importlib.util.find_spec('compression.zstd') is not None
TK2_COMMON = 'UI/LayoutArchive/Common.Product.140.Nin_Ounce_NVN2.blarc.zs'
NX_COMMON = 'UI/LayoutArchive/Common.Product.140.Nin_NX_NVN.blarc.zs'


class CommonArchiveRouting(unittest.TestCase):
    def test_common_archive_per_version(self):
        self.assertEqual(make_romfs_patches.common_archive('v0'), 'UI/LayoutArchive/Common.Product.100.Nin_NX_NVN.blarc.zs')
        self.assertEqual(make_romfs_patches.common_archive('v121'), 'UI/LayoutArchive/Common.Product.110.Nin_NX_NVN.blarc.zs')
        self.assertEqual(make_romfs_patches.common_archive('v143'), NX_COMMON)
        self.assertEqual(make_romfs_patches.common_archive('tk2'), TK2_COMMON)

    def test_build_app_mergeable_overlays(self):
        self.assertEqual(build_app.mergeable_overlays('tk2'), {TK2_COMMON})
        self.assertEqual(build_app.mergeable_overlays('v143'), {NX_COMMON})
        self.assertEqual(build_app.mergeable_overlays('bw2'), set())

    @unittest.skipUnless(HAS_ZSTD, 'needs Python 3.14 (compression.zstd)')
    def test_layout_view_selects_known_archive_and_refuses_silent_nx_fallback(self):
        import layout_view
        both = {NX_COMMON: {}, TK2_COMMON: {}}
        self.assertEqual(layout_view.common_archive_path(both, 'tk2'), TK2_COMMON)
        self.assertEqual(layout_view.common_archive_path(both, 'v143'), NX_COMMON)
        with self.assertRaises(FileNotFoundError) as ctx:
            layout_view.common_archive_path({NX_COMMON: {}}, 'tk2')
        self.assertIn(TK2_COMMON, str(ctx.exception))
        # Unknown versions still fall back to the first Common.Product.*.blarc.zs in the RomFS.
        self.assertEqual(layout_view.common_archive_path({NX_COMMON: {}}, 'custom-future'), NX_COMMON)


@unittest.skipUnless(HAS_ZSTD, 'needs Python 3.14 (compression.zstd)')
class Tk2ModMergeWithBuildPatch(unittest.TestCase):
    """A tk2 UI mod (or make_button_icons --version tk2) that modifies Common.Product.140.Nin_Ounce_NVN2.blarc.zs
    merges cleanly with the build's romfs-patches quick-menu capture edit and any --aspect layout edits, while
    rejecting mods that edit the same SARC member differently."""

    def setUp(self):
        import compression.zstd as zstd
        self.zstd = zstd
        samples = [f'sample {i} '.encode() * (i % 7 + 1) + bytes(range(i % 251)) for i in range(400)]
        self.dictionary = zstd.train_dict(samples, 4096)
        pack = zstd.compress(sarc({'zs.zsdic': self.dictionary.dict_content}))
        self.members = {name: bflan(panes) for name, panes in CAPTURE.items()}
        self.members['blyt/PlayerStatus_00.bflyt'] = b'FLYT_ORIG_LAYOUT_BYTES_000000000'
        self.members['timg/__Combined.bntx'] = b'original tk2 textures' * 40
        self.original = sarc(self.members)
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.romfs = fake_romfs(self.root / 'romfs', {'Pack/ZsDic.pack.zs': pack, TK2_COMMON: self.pack(self.original)})
        self.install_build_patch(aspect_layout=False)
        self.mod = self.root / 'mods/tk2'

    def install_build_patch(self, *, aspect_layout=False, extra_members=None):
        build_members = dict(self.members)
        if aspect_layout:
            layout_bytes = aspect_layout if isinstance(aspect_layout, bytes) else b'FLYT_WIDE_LAYOUT_BYTES_3440x1440'
            build_members['blyt/PlayerStatus_00.bflyt'] = layout_bytes
        if extra_members:
            build_members.update(extra_members)
        build = bytearray(sarc(build_members))
        make_romfs_patches.patch_capture(build, make_romfs_patches.sarc_members(build), 0.0)
        self.build = self.pack(bytes(build))
        (self.root / 'romfs-patches/UI/LayoutArchive').mkdir(parents=True, exist_ok=True)
        (self.root / 'romfs-patches' / TK2_COMMON).write_bytes(self.build)
        (self.root / 'romfs-patches/manifest.tsv').write_text('# path\tsize\tsha256\toriginal_sha256\n' + '\t'.join([
            TK2_COMMON, str(len(self.build)), hashlib.sha256(self.build).hexdigest(),
            hashlib.sha256(self.pack(self.original)).hexdigest(),
        ]) + '\n')

    def tearDown(self):
        self.tmp.cleanup()

    def pack(self, data):
        return self.zstd.compress(data, level=19, zstd_dict=self.dictionary)

    def member(self, raw, name):
        data = self.zstd.decompress(raw, zstd_dict=self.dictionary)
        lo, hi = make_romfs_patches.sarc_members(data)[name]
        return data[lo:hi]

    def test_tk2_ui_mod_merges_with_build_capture_patch(self):
        (self.mod / TK2_COMMON).parent.mkdir(parents=True, exist_ok=True)
        mod_bytes = self.pack(sarc({**self.members, 'timg/__Combined.bntx': b'custom tk2 icons' * 40}))
        (self.mod / TK2_COMMON).write_bytes(mod_bytes)
        result = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(result.returncode, 0, result.stderr)
        merged = (self.mod / TK2_COMMON).read_bytes()
        self.assertEqual(self.member(merged, 'timg/__Combined.bntx'), b'custom tk2 icons' * 40)
        for name in CAPTURE:
            self.assertEqual(self.member(merged, name), self.member(self.build, name))
        lines = [l for l in (self.mod / 'manifest.tsv').read_text().splitlines() if not l.startswith('#')]
        self.assertEqual(lines, ['\t'.join([
            TK2_COMMON, str(len(merged)), hashlib.sha256(merged).hexdigest(),
            hashlib.sha256(self.build).hexdigest(),
        ])])
        self.assertNotIn('tk2', make_mod_manifest.VERSIONS)

    def test_icon_only_mod_merges_with_aspect_layout_romfs_patches(self):
        self.install_build_patch(aspect_layout=True)
        (self.mod / TK2_COMMON).parent.mkdir(parents=True, exist_ok=True)
        # Icon-only mod changes only timg/__Combined.bntx (with a different size than stock) and leaves layout stock.
        mod_icons = b'custom wide-safe tk2 button icons!' * 55
        mod_bytes = self.pack(sarc({**self.members, 'timg/__Combined.bntx': mod_icons}))
        (self.mod / TK2_COMMON).write_bytes(mod_bytes)
        result = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(result.returncode, 0, result.stderr)
        merged = (self.mod / TK2_COMMON).read_bytes()
        self.assertEqual(self.member(merged, 'timg/__Combined.bntx'), mod_icons)
        self.assertEqual(self.member(merged, 'blyt/PlayerStatus_00.bflyt'), b'FLYT_WIDE_LAYOUT_BYTES_3440x1440')
        for name in CAPTURE:
            self.assertEqual(self.member(merged, name), self.member(self.build, name))
        # Re-running against the same --aspect build is idempotent and preserves .mod-original.
        again = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(again.returncode, 0, again.stderr)
        self.assertEqual((self.mod / TK2_COMMON).read_bytes(), merged)
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_bytes)

    def test_conflicting_layout_mod_is_rejected_against_aspect_romfs_patches(self):
        self.install_build_patch(aspect_layout=True)
        (self.mod / TK2_COMMON).parent.mkdir(parents=True, exist_ok=True)
        mod_bytes = self.pack(sarc({
            **self.members,
            'blyt/PlayerStatus_00.bflyt': b'FLYT_MOD_CUSTOM_LAYOUT_CONFLICT!',
        }))
        (self.mod / TK2_COMMON).write_bytes(mod_bytes)
        result = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('the mod changes blyt/PlayerStatus_00.bflyt, which the build patches too', result.stderr)
        self.assertFalse((self.mod / 'manifest.tsv').exists())
        self.assertEqual((self.mod / TK2_COMMON).read_bytes(), mod_bytes)
        self.assertFalse((self.mod / (TK2_COMMON + '.mod-original')).exists())

    def test_switching_aspect_layouts_remerges_from_mod_original_cleanly(self):
        # First merge with 3440x1440 --aspect romfs-patches.
        self.install_build_patch(aspect_layout=b'FLYT_WIDE_LAYOUT_BYTES_3440x1440')
        (self.mod / TK2_COMMON).parent.mkdir(parents=True, exist_ok=True)
        mod_icons = b'custom tk2 button icons for aspect switch!' * 45
        mod_bytes = self.pack(sarc({**self.members, 'timg/__Combined.bntx': mod_icons}))
        (self.mod / TK2_COMMON).write_bytes(mod_bytes)
        first = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertEqual(self.member((self.mod / TK2_COMMON).read_bytes(), 'blyt/PlayerStatus_00.bflyt'),
                         b'FLYT_WIDE_LAYOUT_BYTES_3440x1440')
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_bytes)

        # Now switch romfs-patches to a different --aspect layout (2560x1080) and re-run without touching the mod folder.
        self.install_build_patch(aspect_layout=b'FLYT_WIDE_LAYOUT_BYTES_2560x1080')
        second = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(second.returncode, 0, second.stderr)
        merged = (self.mod / TK2_COMMON).read_bytes()
        self.assertEqual(self.member(merged, 'timg/__Combined.bntx'), mod_icons)
        self.assertEqual(self.member(merged, 'blyt/PlayerStatus_00.bflyt'), b'FLYT_WIDE_LAYOUT_BYTES_2560x1080')
        for name in CAPTURE:
            self.assertEqual(self.member(merged, name), self.member(self.build, name))
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_bytes)
        lines = [l for l in (self.mod / 'manifest.tsv').read_text().splitlines() if not l.startswith('#')]
        self.assertEqual(lines, ['\t'.join([
            TK2_COMMON, str(len(merged)), hashlib.sha256(merged).hexdigest(),
            hashlib.sha256(self.build).hexdigest(),
        ])])

    def test_failed_merge_leaves_target_and_mod_original_intact(self):
        # Establish a merged icon mod with .mod-original on disk.
        self.install_build_patch(aspect_layout=b'FLYT_WIDE_LAYOUT_BYTES_3440x1440')
        (self.mod / TK2_COMMON).parent.mkdir(parents=True, exist_ok=True)
        mod_icons = b'original icon mod bytes kept!' * 40
        mod_bytes = self.pack(sarc({**self.members, 'timg/__Combined.bntx': mod_icons}))
        (self.mod / TK2_COMMON).write_bytes(mod_bytes)
        ok = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(ok.returncode, 0, ok.stderr)
        prev_merged = (self.mod / TK2_COMMON).read_bytes()

        # Case 1: new build patch conflicts with .mod-original's edited texture member -> both files stay intact.
        self.install_build_patch(
            aspect_layout=b'FLYT_WIDE_LAYOUT_BYTES_3440x1440',
            extra_members={'timg/__Combined.bntx': b'BUILD_EDITED_TEXTURES' * 40},
        )
        fail1 = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertNotEqual(fail1.returncode, 0)
        self.assertIn('the mod changes timg/__Combined.bntx, which the build patches too', fail1.stderr)
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_bytes)
        self.assertEqual((self.mod / TK2_COMMON).read_bytes(), prev_merged)

        # Case 2: user drops a conflicting layout mod onto target -> .mod-original and target both stay intact.
        self.install_build_patch(aspect_layout=b'FLYT_WIDE_LAYOUT_BYTES_3440x1440')
        bad_mod = self.pack(sarc({**self.members, 'blyt/PlayerStatus_00.bflyt': b'FLYT_MOD_CUSTOM_LAYOUT_CONFLICT!'}))
        (self.mod / TK2_COMMON).write_bytes(bad_mod)
        fail2 = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertNotEqual(fail2.returncode, 0)
        self.assertIn('the mod changes blyt/PlayerStatus_00.bflyt, which the build patches too', fail2.stderr)
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_bytes)
        self.assertEqual((self.mod / TK2_COMMON).read_bytes(), bad_mod)

    def test_updated_mod_with_matching_build_members_replaces_old_merge(self):
        # User installs a v1 icon mod that already carries the capture edit (like TotK Recomp's UI mods).
        patched_capture = {name: self.member(self.build, name) for name in CAPTURE}
        (self.mod / TK2_COMMON).parent.mkdir(parents=True, exist_ok=True)
        mod_v1 = self.pack(sarc({**self.members, **patched_capture, 'timg/__Combined.bntx': b'ps5 icons v1!' * 40}))
        (self.mod / TK2_COMMON).write_bytes(mod_v1)
        first = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_v1)

        # User replaces target with an updated v2 icon mod that ALSO carries the capture edit: manifest.tsv has v1's
        # merged SHA-256, so the explicit mismatch must treat target as the new user mod rather than reverting to v1.
        mod_v2 = self.pack(sarc({**self.members, **patched_capture, 'timg/__Combined.bntx': b'ps5 icons v2!' * 40}))
        (self.mod / TK2_COMMON).write_bytes(mod_v2)
        second = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(second.returncode, 0, second.stderr)
        self.assertEqual(self.member((self.mod / TK2_COMMON).read_bytes(), 'timg/__Combined.bntx'), b'ps5 icons v2!' * 40)
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_v2)

    def test_target_replace_failure_restores_previous_mod_original(self):
        from unittest import mock
        (self.mod / TK2_COMMON).parent.mkdir(parents=True, exist_ok=True)
        mod_v1 = self.pack(sarc({**self.members, 'timg/__Combined.bntx': b'icons v1 backup!' * 40}))
        (self.mod / TK2_COMMON).write_bytes(mod_v1)
        ok = run_mod_manifest(self.mod, '--romfs', self.romfs, '--version', 'tk2')
        self.assertEqual(ok.returncode, 0, ok.stderr)
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_v1)

        # Pre-existing user .mod-original.bak file must never be overwritten or deleted.
        user_bak = self.mod / (TK2_COMMON + '.mod-original.bak')
        user_bak.write_bytes(b'user pre-existing backup bytes')

        # Drop v2 onto target and simulate an OSError on the final tmp.replace(target) swap.
        mod_v2 = self.pack(sarc({**self.members, 'timg/__Combined.bntx': b'icons v2 failed!' * 40}))
        target = self.mod / TK2_COMMON
        target.write_bytes(mod_v2)
        index = make_mod_manifest.read_index(self.romfs / 'runtime-index.bin')
        build_sha = hashlib.sha256(self.build).hexdigest()
        real_replace = Path.replace

        def flaky_replace(path_self, dest):
            if dest == target:
                raise OSError('simulated target replace failure')
            return real_replace(path_self, dest)

        with mock.patch.object(Path, 'replace', flaky_replace):
            with self.assertRaises(OSError):
                make_mod_manifest.merge_build_patch(
                    self.mod, TK2_COMMON, self.romfs, index, self.root / 'romfs-patches', build_sha
                )
        self.assertEqual((self.mod / (TK2_COMMON + '.mod-original')).read_bytes(), mod_v1)
        self.assertEqual(target.read_bytes(), mod_v2)
        self.assertEqual(user_bak.read_bytes(), b'user pre-existing backup bytes')
        leftovers = [p.name for p in target.parent.iterdir() if '.tmp.' in p.name or '.orig-bak.' in p.name]
        self.assertEqual(leftovers, [])

        # A successful v2 merge also leaves the user's pre-existing .mod-original.bak untouched.
        self.assertTrue(make_mod_manifest.merge_build_patch(
            self.mod, TK2_COMMON, self.romfs, index, self.root / 'romfs-patches', build_sha
        ))
        self.assertEqual(user_bak.read_bytes(), b'user pre-existing backup bytes')
        leftovers = [p.name for p in target.parent.iterdir() if '.tmp.' in p.name or '.orig-bak.' in p.name]
        self.assertEqual(leftovers, [])


if __name__ == '__main__':
    unittest.main()
