"""The TMNT app's icon comes from the player's own game file (its control data), never from the repository.

MNG Launcher draws a game's case from the built app's icon (launcher/Sources/MNGBuilder/HomePage.swift picturePath:
Info.plist CFBundleIconFile, else AppIcon, in Contents/Resources); the TMNT build made none, so its case was plain
(2026-12-02). Fakes only: no game file, no keys, nothing is signed or launched."""
import argparse
import hashlib
import json
import plistlib
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[3]
SCRIPTS = ROOT / 'games/tmnt/scripts'
sys.path[:0] = [str(SCRIPTS), str(ROOT)]
import package_private  # noqa: E402
import build_app  # noqa: E402  (after it: build_app puts totk's scripts, an extract_exefs of their own, on the path)

# the smallest well-formed icns: header ('icns', total length) and one empty element
ICNS = b'icns' + struct.pack('>I', 16) + b'ic07' + struct.pack('>I', 8)


def build_argv(root):
    game = root / 'game.nsp'; game.write_bytes(b'base game fixture')
    keys = root / 'prod.keys'; keys.write_text('fixture')
    work = root / 'work'
    return game, keys, work, ['build.py', str(game), '-k', str(keys), '--work', str(work), '-o', str(root / 'TMNT.app')]


class FakeSteps:
    """subprocess.run for build.py: the extractors make their outputs; the icon step makes an icon, or fails."""
    def __init__(self, icon=True):
        self.icon = icon
        self.calls = []

    def __call__(self, argv, **kwargs):
        self.calls.append([str(a) for a in argv])
        name = Path(argv[1]).name
        output = Path(argv[argv.index('--output') + 1]) if '--output' in argv else None
        if name == 'extract_exefs.py':
            output.mkdir(); (output / 'main').write_text('verified fixture')
            (output.parent / 'extraction-manifest.json').write_text('{}')
        elif name == 'extract_romfs.py':
            output.mkdir(); (output / 'romfs.bin').write_text('verified fixture'); (output / 'index.json').write_text('{}')
        elif name == 'extract_app_icon.py':
            if not self.icon:
                raise subprocess.CalledProcessError(1, argv)
            output.write_bytes(ICNS)

    def named(self, script):
        return [c for c in self.calls if Path(c[1]).name == script]


class BuildTakesTheIconFromTheGameFile(unittest.TestCase):
    def setUp(self):
        self.entry = runpy.run_path(str(ROOT / 'games/tmnt/build.py'))

    def build(self, argv, fake):
        with mock.patch.object(sys, 'argv', argv), mock.patch('subprocess.run', side_effect=fake):
            self.entry['main']()

    def test_icon_step_reads_the_base_file_and_the_bundle_gets_it(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); game, keys, work, argv = build_argv(root)
            fake = FakeSteps()
            self.build(argv, fake)
            [icon_call] = fake.named('extract_app_icon.py')
            self.assertEqual(icon_call[2], str(game))
            self.assertEqual(icon_call[icon_call.index('--keys') + 1], str(keys))
            icon = work.resolve() / 'full/AppIcon.icns'
            self.assertEqual(icon.read_bytes(), ICNS)
            [bundle] = fake.named('build_private_bundle.py')
            self.assertEqual(bundle[bundle.index('--icon') + 1], str(icon))

    def test_a_rebuild_reuses_the_icon_in_the_work_folder(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); _, _, work, argv = build_argv(root)
            self.build(argv, FakeSteps())
            again = FakeSteps()
            self.build(argv, again)
            self.assertEqual(again.named('extract_app_icon.py'), [])
            [bundle] = again.named('build_private_bundle.py')
            self.assertEqual(bundle[bundle.index('--icon') + 1], str(work.resolve() / 'full/AppIcon.icns'))

    def test_a_broken_icon_in_the_work_folder_is_extracted_again(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); _, _, work, argv = build_argv(root)
            self.build(argv, FakeSteps())
            (work / 'full/AppIcon.icns').write_bytes(ICNS[:10])   # cut short
            again = FakeSteps()
            self.build(argv, again)
            self.assertEqual(len(again.named('extract_app_icon.py')), 1)
            self.assertEqual((work / 'full/AppIcon.icns').read_bytes(), ICNS)

    def test_a_failed_extraction_does_not_fail_the_build(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); _, _, work, argv = build_argv(root)
            fake = FakeSteps(icon=False)
            self.build(argv, fake)   # no exception
            self.assertEqual(len(fake.named('extract_app_icon.py')), 1)
            [bundle] = fake.named('build_private_bundle.py')
            self.assertNotIn('--icon', bundle)
            self.assertFalse((work / 'full/AppIcon.icns').exists())


def synthetic_jpeg(folder):
    """A 4x4 single-colour JPEG made here (a BMP converted by sips): no game art."""
    row = bytes([40, 160, 220]) * 4
    pixels = row * 4
    bmp = folder / 'colour.bmp'
    bmp.write_bytes(b'BM' + struct.pack('<IHHI', 54 + len(pixels), 0, 0, 54)
                    + struct.pack('<IiiHHIIiiII', 40, 4, 4, 1, 24, 0, len(pixels), 2835, 2835, 0, 0) + pixels)
    jpeg = folder / 'colour.jpg'
    subprocess.run(['sips', '-s', 'format', 'jpeg', str(bmp), '--out', str(jpeg)], check=True, capture_output=True)
    return jpeg.read_bytes()


@unittest.skipUnless(shutil.which('sips') and shutil.which('iconutil'), 'macOS image tools')
class IconFile(unittest.TestCase):
    def test_a_jpeg_becomes_a_whole_icns(self):
        from extract_app_icon import write_icns, valid_icon
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); output = root / 'work/AppIcon.icns'
            write_icns(synthetic_jpeg(root), output)
            self.assertTrue(valid_icon(output))
            self.assertEqual([p.name for p in output.parent.iterdir()], ['AppIcon.icns'])   # no partial left

    def test_a_failed_conversion_leaves_no_icon(self):
        from extract_app_icon import write_icns
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / 'AppIcon.icns'
            with self.assertRaises(subprocess.CalledProcessError):
                write_icns(b'\xff\xd8\xff not really a jpeg', output)
            self.assertFalse(output.exists())

    def test_the_icon_is_never_written_into_the_repository(self):
        import extract_app_icon
        argv = ['extract_app_icon.py', 'game.nsp', '--keys', 'prod.keys', '--output', str(ROOT / 'AppIcon.icns')]
        with mock.patch.object(sys, 'argv', argv), mock.patch.object(extract_app_icon, 'icon_jpeg') as read:
            with self.assertRaisesRegex(ValueError, 'outside the repository'):
                extract_app_icon.main()
        read.assert_not_called()
        self.assertFalse((ROOT / 'AppIcon.icns').exists())


def romfs_image(files):
    """A RomFS of files in its root folder (the layout extract_romfs.index_romfs reads)."""
    entries, data = b'', b''
    for i, (name, payload) in enumerate(files):
        name = name.encode(); padded = name + bytes(-len(name) % 4)
        following = len(entries) + 32 + len(padded)
        entries += struct.pack('<IIQQII', 0, following if i + 1 < len(files) else 0xffffffff, len(data), len(payload),
                               0xffffffff, len(name)) + padded
        data += payload + bytes(-len(payload) % 16)
    root = struct.pack('<6I', 0, 0xffffffff, 0xffffffff, 0, 0xffffffff, 0)
    tables = [struct.pack('<I', 0), root, struct.pack('<I', 0), entries]
    offsets, at = [], 80
    for table in tables:
        offsets.append((at, len(table))); at += len(table)
    start = at + (-at % 16)
    header = struct.pack('<10Q', 80, *[v for pair in offsets for v in pair], start)
    return header + b''.join(tables) + bytes(start - at) + data


def control_section(image, block=1 << 12):
    """An unencrypted control NCA: header (section 0: RomFS, IVFC, AES-CTR) and its six IVFC levels."""
    def hashes(level):
        return b''.join(hashlib.sha256(level[i:i + block].ljust(block, b'\0')).digest() for i in range(0, len(level), block))
    levels = [image]
    for _ in range(5):
        levels.insert(0, hashes(levels[0]))
    master = hashes(levels[0])
    section, places = b'', []
    for level in levels:
        places.append((len(section), len(level)))
        section += level + bytes(-len(level) % block)
    fs = bytearray(512)
    fs[2:5] = bytes([0, 3, 3]); fs[8:12] = b'IVFC'
    struct.pack_into('<III', fs, 12, 0x20000, 32, 7)
    for j, (offset, size) in enumerate(places):
        struct.pack_into('<QQII', fs, 0x18 + j * 24, offset, size, block.bit_length() - 1, 0)
    fs[0xc8:0xe8] = master
    hdr = bytearray(0xc00)
    start = 0xc00 // 512
    struct.pack_into('<II', hdr, 0x240, start, start + (len(section) + 511) // 512)
    hdr[0x400:0x600] = fs
    hdr[0x280:0x2a0] = hashlib.sha256(fs).digest()
    return bytes(hdr), bytearray(bytes(0xc00) + section + bytes(-len(section) % 512))


class ControlData(unittest.TestCase):
    def read(self, nca, hdr):
        import io
        import extract_app_icon
        with mock.patch.object(extract_app_icon, 'nca_ctr_key', return_value=bytes(16)), \
                mock.patch.object(extract_app_icon, 'decrypt', side_effect=lambda key, mode, data: data):
            image = extract_app_icon.control_romfs(io.BytesIO(bytes(nca)), {'nca_offset': 0}, hdr, {}, {})
        return extract_app_icon.icon_in_romfs(image)

    def test_the_icon_of_the_first_language_in_the_verified_romfs(self):
        english, japanese = b'\xff\xd8\xff english', b'\xff\xd8\xff japanese'
        image = romfs_image([('control.nacp', b'names'), ('icon_Japanese.dat', japanese), ('icon_AmericanEnglish.dat', english)])
        self.assertEqual(self.read(*reversed(control_section(image))), english)

    def test_a_changed_byte_fails_the_ivfc_check(self):
        image = romfs_image([('icon_AmericanEnglish.dat', b'\xff\xd8\xff english')])
        hdr, nca = control_section(image)
        nca[0xc00 + 5 * 4096 + 100] ^= 1   # a byte of the RomFS itself (level 5, after five one-block hash levels)
        with self.assertRaisesRegex(ValueError, 'IVFC level 5'):
            self.read(nca, hdr)

    def test_control_data_without_an_icon_is_an_error(self):
        image = romfs_image([('control.nacp', b'names')])
        with self.assertRaisesRegex(ValueError, 'No icon'):
            self.read(*reversed(control_section(image)))

    def test_only_tmnts_one_control_nca(self):
        from extract_app_icon import control_record, TITLE
        mine = ({'content_type': 2, 'title_id': TITLE}, b'hdr')
        self.assertEqual(control_record([({'content_type': 0, 'title_id': TITLE}, b''), mine]), mine)
        for records in ([], [({'content_type': 2, 'title_id': '0100000000000000'}, b'')], [mine, mine]):
            with self.assertRaisesRegex(ValueError, 'one control NCA'):
                control_record(records)


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def assemble_inputs(root, icon):
    """Verified-looking inputs for package_private.assemble; its game checks are patched in AppIconInTheApp."""
    rewritten = root / 'rewritten'; rewritten.mkdir()
    modules = {}
    for name in ('main', 'sdk', 'subsdk0', 'subsdk2', 'subsdk1'):
        for suffix in package_private.SUFFIXES:
            (rewritten / f'{name}.{suffix}').write_text(f'{name}.{suffix}')
        modules[name] = {'exit_code': 0, 'outputs': {}}
    (rewritten / 'report.json').write_text(json.dumps({'options': {
        'ruleset': 'native', 'private_gates': False, 'tmnt_graphics_gates': True}, 'modules': modules}))
    romfs = root / 'romfs'; romfs.mkdir(); (romfs / 'romfs.bin').write_bytes(b'romfs')
    (romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': digest(romfs / 'romfs.bin'), 'files': []}))
    resources = root / 'resources'; resources.mkdir(); (resources / 'runtime-index.bin').write_bytes(b'index')
    (resources / 'romfs_config.h').write_text(f'"{digest(resources / "runtime-index.bin")}" "{digest(romfs / "romfs.bin")}"')
    prepared = root / 'nro-prepared'; prepared.mkdir(); (prepared / 'module.nro').write_bytes(b'nro')
    nro = root / 'nro-rewritten'; nro.mkdir()
    for suffix in package_private.SUFFIXES:
        (nro / f'nro.{suffix}').write_text(suffix)
    generated = root / 'build'; generated.mkdir()
    tools = {}
    for name in ('tmnt-native', 'totk_xlate', 'spirv-cross'):
        tool = generated / name; tool.write_text('#!/bin/sh\n'); tool.chmod(0o755); tools[name] = tool
    return argparse.Namespace(native=tools['tmnt-native'], rewritten=rewritten, nro_prepared=prepared, nro_rewritten=nro,
                              romfs=romfs, resources=resources, shader_service=tools['totk_xlate'],
                              spirv_cross=tools['spirv-cross'], fonts=None, link_romfs=False, app=True,
                              out=root / 'apps/TMNT.app', work=root / 'work', icon=icon)


def game_checks():
    return [mock.patch.object(package_private, 'verify_nro_report'), mock.patch.object(package_private, 'check_supported_romfs'),
            mock.patch.object(package_private, 'language_patch', return_value={})]


class AppIconInTheApp(unittest.TestCase):
    def assemble(self, root, icon):
        args = assemble_inputs(root, icon)
        patches = game_checks()
        for patch in patches:
            patch.start()
        try:
            return package_private.assemble(args)
        finally:
            for patch in patches:
                patch.stop()

    def test_the_icon_lands_in_the_app_named_by_its_info_plist(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); icon = root / 'AppIcon.icns'; icon.write_bytes(ICNS)
            app = self.assemble(root, icon)
            info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
            self.assertEqual(info['CFBundleIconFile'], 'AppIcon')
            self.assertEqual((app / 'Contents/Resources/AppIcon.icns').read_bytes(), ICNS)

    def test_without_an_icon_the_app_names_none(self):
        with tempfile.TemporaryDirectory() as temp:
            app = self.assemble(Path(temp), None)
            info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
            self.assertNotIn('CFBundleIconFile', info)
            self.assertFalse((app / 'Contents/Resources/AppIcon.icns').exists())

    def test_a_file_that_is_not_an_icon_is_refused_before_anything_is_written(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); icon = root / 'AppIcon.icns'; icon.write_bytes(b'\xff\xd8 a jpeg')
            with self.assertRaisesRegex(ValueError, 'icon'):
                self.assemble(root, icon)
            self.assertFalse((root / 'apps/TMNT.app').exists())

    def test_the_icon_is_in_the_app_when_the_app_is_signed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); icon = root / 'AppIcon.icns'; icon.write_bytes(ICNS)
            args = assemble_inputs(root, icon)
            generated = args.native.parent
            (generated / 'shader-seed').mkdir(); (generated / 'pipeline-archive').mkdir()
            for name in ('pso_manifest.tsv', 'shader-map.tsv', 'runtime_tables.h', 'romfs_config.h',
                         'shared_fonts_config.h', 'tmnt_nro_digest.h'):
                (generated / name).write_text(name)
            licence = root / 'dependency'; licence.mkdir(); (licence / 'LICENSE').write_text('licence')
            signed_apps, real_run = [], subprocess.run

            def run(argv, **kwargs):
                argv = [str(a) for a in argv]
                if argv[0] == 'git':
                    return real_run(argv, **kwargs)
                if argv[:2] == ['codesign', '--force'] and argv[-1].endswith('.app'):
                    app = Path(argv[-1])
                    info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
                    signed_apps.append((info.get('CFBundleIconFile'), (app / 'Contents/Resources/AppIcon.icns').is_file(),
                                        any(a.startswith('-r=designated => identifier') for a in argv),
                                        info.get('MNGSourceCommit')))
                return subprocess.CompletedProcess(argv, 0)
            patches = game_checks() + [
                mock.patch('tmnt_shaders.prepare'), mock.patch('tmnt_pipelines.mac_pipelines', return_value=generated / 'pipeline-archive'),
                mock.patch('tmnt_pipelines.check_archive_lists'),
                mock.patch.object(package_private, 'signed_bundle', return_value=root / 'ShaderData.bundle'),
                mock.patch.object(package_private, 'link_data'),
                mock.patch.object(package_private, 'install_app', side_effect=lambda new, out, remove: remove('the app before it')),
                mock.patch.object(package_private, 'check_installed'),
                mock.patch('build_app.wait_until_closed'), mock.patch('tools.deps.source', return_value=licence),
                mock.patch('tools.deps.spirv_cross_source', return_value=licence),
                mock.patch.object(package_private.subprocess, 'run', side_effect=run)]
            for patch in patches:
                patch.start()
            try:
                package_private.pack(args)
                # asked in its place, with what goes back when it does not start (build_app.check_installed)
                package_private.check_installed.assert_called_once_with(
                    args.out.resolve(), args.work.resolve() / 'logs', ['the app before it'])
            finally:
                for patch in patches:
                    patch.stop()
            self.assertEqual(signed_apps, [('AppIcon', True, True, build_app.source_commit())])


if __name__ == '__main__':
    unittest.main()
