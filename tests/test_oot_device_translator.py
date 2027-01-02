"""Ocarina of Time's iPhone / iPad on-device shader translator (games/oot/prebuilt/ios-arm64).

Checks the prebuilt NativeAOT static library, bootstrap object, SHA-256 checksums, patch recipe parity with
build_shader_service.py, Mach-O arm64 / IOS platform and minos <= 26.0 compliance, clean iOS symbol surface
(no oot_spirv_tools dependency on iOS), and games/oot/build.py reusing build_app.build_device_translator to
produce build/ios-xlate/{libtotk_xlate_bootstrap.o,libtotk_xlate.a,libtotk_spirv_cross.a} for build_ipa.py."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / 'tools'))

import build_app  # noqa: E402
import macho_minos  # noqa: E402

OOT = REPO / 'games/oot'
XLATE = OOT / 'tools/totk_xlate'
PREBUILT = OOT / 'prebuilt/ios-arm64'
LIB = PREBUILT / 'libtotk_xlate.a'
BOOTSTRAP = PREBUILT / 'libtotk_xlate_bootstrap.o'

MH_MAGIC_64 = 0xfeedfacf
CPU_TYPE_ARM64 = 0x0100000c
LC_BUILD_VERSION = 0x32
PLATFORM_IOS = 2


def _inspect_macho(data, name):
    """Return list of (platform, minos_str) LC_BUILD_VERSION entries for a thin 64-bit arm64 Mach-O object."""
    if len(data) < 32:
        raise AssertionError(f'{name}: truncated Mach-O ({len(data)} bytes)')
    magic, cputype, _cpusub, _filetype, ncmds, sizeofcmds = struct.unpack_from('<IIIIII', data, 0)
    if magic != MH_MAGIC_64:
        raise AssertionError(f'{name}: expected 64-bit Mach-O magic 0x{MH_MAGIC_64:x}, got 0x{magic:x}')
    if cputype != CPU_TYPE_ARM64:
        raise AssertionError(f'{name}: expected arm64 cputype 0x{CPU_TYPE_ARM64:x}, got 0x{cputype:x}')
    at, end = 32, 32 + sizeofcmds
    builds = []
    for _ in range(ncmds):
        if at + 8 > end or at + 8 > len(data):
            raise AssertionError(f'{name}: malformed load command table')
        cmd, size = struct.unpack_from('<II', data, at)
        if size < 8 or at + size > end:
            raise AssertionError(f'{name}: invalid load command size {size}')
        if cmd == LC_BUILD_VERSION:
            platform, minos = struct.unpack_from('<II', data, at + 8)
            builds.append((platform, macho_minos.version_text(minos)))
        at += size
    return builds


def _recipe(path):
    return [line.strip() for line in path.read_text().splitlines()
            if line.strip() and not line.lstrip().startswith('#')]


class OotDeviceTranslatorArtifacts(unittest.TestCase):
    def test_prebuilt_files_match_recorded_sha256(self):
        self.assertTrue((PREBUILT / 'README.md').is_file())
        for path in (LIB, BOOTSTRAP):
            with self.subTest(file=path.name):
                self.assertTrue(path.is_file() and not path.is_symlink(), path)
                want = (PREBUILT / (path.name + '.sha256')).read_text().split()[0]
                self.assertRegex(want, r'^[0-9a-f]{64}$')
                self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), want)

    def test_recipe_matches_oot_patches_in_sorted_order(self):
        recipe_file = PREBUILT / 'libtotk_xlate.patches'
        self.assertTrue(recipe_file.is_file())
        listed = _recipe(recipe_file)
        actual = sorted(p.name for p in (XLATE / 'patches').glob('*.patch'))
        self.assertTrue(actual)
        self.assertEqual(listed, actual, 'libtotk_xlate.patches must match games/oot/tools/totk_xlate/patches/*.patch')

    def test_macho_platform_arm64_ios_and_minos_limit(self):
        """Every Mach-O object in libtotk_xlate_bootstrap.o and libtotk_xlate.a must be arm64 IOS with minos <= 26.0."""
        boot_builds = _inspect_macho(BOOTSTRAP.read_bytes(), BOOTSTRAP.name)
        self.assertTrue(boot_builds, 'bootstrap object has no LC_BUILD_VERSION')
        for plat, minos in boot_builds:
            self.assertEqual(plat, PLATFORM_IOS, f'{BOOTSTRAP.name}: expected IOS platform (2), got {plat}')
            self.assertLessEqual(macho_minos.version_tuple(minos), (26, 0, 0), f'{BOOTSTRAP.name}: minos {minos} > 26.0')

        archive_members = list(macho_minos._archive(LIB.read_bytes()))
        self.assertGreater(len(archive_members), 0, 'libtotk_xlate.a contains no archive members')
        checked = 0
        for member_name, body in archive_members:
            if len(body) >= 4 and struct.unpack_from('<I', body, 0)[0] == MH_MAGIC_64:
                checked += 1
                builds = _inspect_macho(body, f'{LIB.name}({member_name})')
                self.assertTrue(builds, f'{LIB.name}({member_name}) has no LC_BUILD_VERSION')
                for plat, minos in builds:
                    self.assertEqual(plat, PLATFORM_IOS, f'{member_name}: expected IOS platform (2), got {plat}')
                    self.assertLessEqual(macho_minos.version_tuple(minos), (26, 0, 0), f'{member_name}: minos {minos} > 26.0')
        self.assertGreater(checked, 0, 'no 64-bit Mach-O members found in libtotk_xlate.a')
        self.assertEqual(macho_minos.too_new([PREBUILT], '26.0'), [])

    @unittest.skipUnless(sys.platform == 'darwin' and shutil.which('nm'), 'requires macOS nm')
    def test_archive_exports_and_clean_ios_symbols(self):
        """Exports totk_xlate_init/request, resolves only totk_spirv_cross externally, and drops oot_spirv_tools."""
        out = subprocess.check_output(['nm', '-g', str(LIB)], text=True, stderr=subprocess.DEVNULL)
        defined = {m.group(1) for m in re.finditer(r'^[0-9a-f]+\s+[TS]\s+(_\S+)$', out, re.M)}
        undefined = {m.group(1) for m in re.finditer(r'^\s+U\s+(_\S+)$', out, re.M)}
        self.assertIn('_totk_xlate_init', defined)
        self.assertIn('_totk_xlate_request', defined)
        self.assertNotIn('_oot_raw_write_proof', defined)
        self.assertIn('_totk_spirv_cross_msl', undefined)
        self.assertIn('_totk_spirv_cross_free', undefined)
        for forbidden in ('_oot_spirv_ssa', '_oot_spirv_ssa_free'):
            self.assertNotIn(forbidden, undefined, f'unexpected unresolved iOS symbol: {forbidden}')
        blob = LIB.read_bytes()
        for needle in (b'oot_spirv_tools', b'oot_spirv_ssa', b'oot_spirv_ssa_free'):
            self.assertNotIn(needle, blob, f'unexpected residual lazy P/Invoke string in {LIB.name}: {needle!r}')


class OotDeviceTranslatorSources(unittest.TestCase):
    def test_publish_script_and_csproj_target_oot(self):
        script = (XLATE / 'publish_ios_lib.sh').read_text()
        self.assertIn('games/oot/prebuilt/ios-arm64', script)
        self.assertIn('games/oot/third_party/ryujinx', script)
        self.assertIn('libtotk_xlate.patches', script)
        self.assertNotIn('games/totk/prebuilt/ios-arm64', script)
        self.assertNotIn('$REPO/vendor/ryujinx', script)
        self.assertIn('cp "$PACK/libbootstrapperdll.o" "$OUT/libtotk_xlate_bootstrap.o"', script)

        csproj = (XLATE / 'totk_xlate.csproj').read_text()
        self.assertRegex(csproj, r"Condition=\"'\$\(TotkXlateLib\)' == 'true'\">\s*<OutputType>Library</OutputType>\s*<NativeLib>Static</NativeLib>")
        self.assertIn('<Compile Remove="RawWriteProofExports.cs" />', csproj)
        self.assertIn('<DirectPInvoke Include="totk_spirv_cross" />', csproj)
        self.assertIn('<ProjectReference Include="$(RyuSrc)/src/Spv.Generator/Spv.Generator.csproj" />', csproj)

        capsule = (XLATE / 'RawWriteCapsule.cs').read_text()
        self.assertIn('if (OperatingSystem.IsIOS()) return null;', capsule)

        exports = (XLATE / 'LibExports.cs').read_text()
        self.assertIn('EntryPoint = "totk_xlate_init"', exports)
        self.assertIn('EntryPoint = "totk_xlate_request"', exports)
        self.assertIn('ShaderService.HandleLine(', exports)

    def test_oot_build_reuses_build_app_device_translator_before_build_ipa(self):
        source = (OOT / 'build.py').read_text()
        device_block = source[source.index('    if device:'):source.index('    else:\n     package_app(')]
        self.assertIn('build_helpers().build_device_translator(tree, logs)', device_block)
        self.assertLess(device_block.index('build_helpers().build_device_translator(tree, logs)'),
                        device_block.index("ios/tools/build_ipa.py"))


class OotBuildDeviceTranslatorContract(unittest.TestCase):
    def _stage_tree(self, root):
        tree = root / 'oot'
        logs = root / 'logs'
        logs.mkdir(parents=True)
        prebuilt = tree / 'prebuilt/ios-arm64'
        prebuilt.mkdir(parents=True)
        for name, data in (('libtotk_xlate.a', b'fake-oot-xlate-archive'),
                           ('libtotk_xlate_bootstrap.o', b'fake-oot-bootstrap-obj')):
            (prebuilt / name).write_bytes(data)
            (prebuilt / (name + '.sha256')).write_text(hashlib.sha256(data).hexdigest() + '\n')
        inproc = tree / 'tools/totk_xlate/spirv_cross_inproc.cpp'
        inproc.parent.mkdir(parents=True)
        inproc.write_text('// inproc stub\n')
        spvc = tree / 'tooling/spirv-cross'
        spvc.mkdir(parents=True)
        for name in build_app.SPIRV_CROSS_SOURCES:
            (spvc / name).write_text('// stub\n')
        return tree, logs

    def test_build_device_translator_fails_on_checksum_mismatch_or_missing_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree, logs = self._stage_tree(Path(tmp))
            (tree / 'prebuilt/ios-arm64/libtotk_xlate.a').write_bytes(b'corrupted')
            with self.assertRaisesRegex(build_app.BuildError, 'libtotk_xlate.a: not the file this repository ships'):
                build_app.build_device_translator(tree, logs)

        with tempfile.TemporaryDirectory() as tmp:
            tree, logs = self._stage_tree(Path(tmp))
            (tree / 'prebuilt/ios-arm64/libtotk_xlate_bootstrap.o').unlink()
            with self.assertRaisesRegex(build_app.BuildError, 'libtotk_xlate_bootstrap.o: not the file this repository ships'):
                build_app.build_device_translator(tree, logs)

    def test_build_device_translator_produces_three_file_build_ipa_contract(self):
        with tempfile.TemporaryDirectory() as tmp:
            tree, logs = self._stage_tree(Path(tmp))
            recorded = []

            def fake_run(cmd, log, **_kwargs):
                cmd_s = [str(x) for x in cmd]
                recorded.append(cmd_s)
                if 'clang++' in cmd_s:
                    out_obj = Path(cmd_s[cmd_s.index('-o') + 1])
                    out_obj.parent.mkdir(parents=True, exist_ok=True)
                    out_obj.write_bytes(b'obj')
                elif 'ar' in cmd_s:
                    out_ar = Path(cmd_s[cmd_s.index('rcs') + 1])
                    out_ar.parent.mkdir(parents=True, exist_ok=True)
                    out_ar.write_bytes(b'ar')

            with mock.patch.object(build_app, 'spirv_cross_sources'), \
                 mock.patch.object(build_app, 'run', side_effect=fake_run):
                build_app.build_device_translator(tree, logs)

            out = tree / 'build/ios-xlate'
            for name in ('libtotk_xlate_bootstrap.o', 'libtotk_xlate.a', 'libtotk_spirv_cross.a'):
                self.assertTrue((out / name).is_file(), f'missing {name}')
            self.assertEqual((out / 'libtotk_xlate.a').read_bytes(), b'fake-oot-xlate-archive')
            self.assertEqual((out / 'libtotk_xlate_bootstrap.o').read_bytes(), b'fake-oot-bootstrap-obj')

            compile_cmds = [c for c in recorded if 'clang++' in c]
            ar_cmds = [c for c in recorded if 'ar' in c]
            self.assertEqual(len(ar_cmds), 1)
            self.assertEqual(len(compile_cmds), len([n for n in build_app.SPIRV_CROSS_SOURCES if n != 'main.cpp']) + 1)
            for cmd in compile_cmds:
                self.assertIn('iphoneos', cmd)
                self.assertIn('arm64-apple-ios26.0', cmd)
            self.assertTrue(any(str(tree / 'tools/totk_xlate/spirv_cross_inproc.cpp') in cmd for cmd in compile_cmds))

    def test_record_ns2_device_build_records_oot_prebuilt_device_translator(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tree = root / 'oot'
            for rel in ('Makefile', 'ios/project.yml', 'ios/project.generated.yml',
                        'ios/Gen/ios_embed.h', 'build/shader-seed/oot/seed-manifest.json',
                        'prebuilt/ios-arm64/libtotk_xlate.a', 'prebuilt/macos-arm64/totk_xlate'):
                p = tree / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(b'x')
            (tree / 'ios/Gen/modules').mkdir(parents=True, exist_ok=True)
            out = root / 'OcarinaOfTime.ipa'
            out.write_bytes(b'ipa')
            seed_dir = root / 'OcarinaOfTime-shader-seed'
            seed_dir.mkdir()
            (seed_dir / 'seed-manifest.json').write_text('{}')
            args = types.SimpleNamespace(platform='ios', ios_game_data='documents', device_gpu=None)
            g = dict(version='oot', expected={}, folder=OOT, executable='OcarinaOfTime',
                     depth_mode='runtime-device-state', shader_chain='oot-native-v30-voteu-uniform-predicate')
            build_app.record_ns2_device_build(tree, out, g, args)
            rec = json.loads((root / 'OcarinaOfTime-build-record.json').read_text())
            self.assertIn('prebuilt/ios-arm64/libtotk_xlate.a', rec['source_sha256'])
            self.assertIn('prebuilt/macos-arm64/totk_xlate', rec['source_sha256'])


if __name__ == '__main__':
    unittest.main()
