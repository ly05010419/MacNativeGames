"""Patched shader variants the game compiled from rewritten source while it was played (kept by the runtime as
variants/<SHA-256>.metal in the shader cache) are compiled ahead with the startup shaders and go into the app."""
import hashlib
import json
import os
from pathlib import Path
import stat
import tempfile
import unittest
from unittest.mock import patch
import build_app


class VariantLibs(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.tree, self.logs = self.root/'tree', self.root/'logs'
        seed = self.tree/'build/shader-seed/v143'; seed.mkdir(parents=True)
        (seed/'a_b.metal').write_text('// startup shader')
        self.variants = self.root/'variants'; self.variants.mkdir()
        self.good = self.put('// patched variant')
        (self.variants/('0'*64+'.metal')).write_text('// a name that is not its digest')   # skipped
        compiler = self.root/'metal'   # copies the source to the output, as a stand-in for the Metal compiler
        compiler.write_text('#!/bin/sh\nwhile [ "$1" != "-o" ]; do shift; done\ncp "$3" "$2"\n')
        compiler.chmod(compiler.stat().st_mode | stat.S_IEXEC)
        self.compiler = compiler

    def put(self, text):
        digest = hashlib.sha256(text.encode()).hexdigest()
        (self.variants/f'{digest}.metal').write_text(text)
        return digest

    def build(self):
        with patch.object(build_app, 'metal_compiler', return_value=(str(self.compiler), 'fake 1', dict(os.environ))), \
                patch.object(build_app, 'variant_folder', return_value=self.variants), patch.object(build_app, 'say'):
            build_app.step_shader_libs(self.tree, self.logs, version='v143')

    def test_variants_are_compiled_with_the_startup_shaders_and_listed(self):
        self.build()
        libs = self.tree/'build/shader-libs'
        self.assertTrue((libs/f'{self.good}.metallib').is_file())
        self.assertEqual((libs/f'{self.good}.metallib').read_text(), '// patched variant')
        self.assertTrue((libs/(hashlib.sha256(b'// startup shader').hexdigest()+'.metallib')).is_file())
        self.assertFalse((libs/('0'*64+'.metallib')).exists())
        self.assertEqual(json.loads((libs/'variants-v143.json').read_text()), [self.good])

    def test_the_app_takes_the_listed_variant_libraries(self):
        self.build()   # what the app's shader data bundle carries (build_app.shader_bundle): the startup shaders' and the variants'
        startup = hashlib.sha256(b'// startup shader').hexdigest()
        libs = build_app.shader_libs_of(self.tree, 'v143', {'files': {'a_b.metal': startup}})
        self.assertEqual([p.name for p in libs], [f'{startup}.metallib', f'{self.good}.metallib'])

    def test_refused_sources_are_recorded_for_this_compiler(self):
        (self.tree/'build/shader-seed/v143/c_d.metal').write_text('// refuse me')
        self.compiler.write_text('#!/bin/sh\nfor a; do last=$a; done\ngrep -q refuse "$last" && exit 1\n'
                                 'while [ "$1" != "-o" ]; do shift; done\ncp "$3" "$2"\n')   # the source is the last argument
        self.build()
        refused = hashlib.sha256(b'// refuse me').hexdigest()
        self.assertEqual(json.loads((self.tree/'build/shader-libs'/build_app.REFUSED_LIBS).read_text()), [refused])
        self.assertEqual(build_app.refused_shader_libs(self.tree, 'fake 1'), {refused})
        self.assertEqual(build_app.refused_shader_libs(self.tree, 'another compiler'), frozenset())   # it may take them
        self.assertEqual(build_app.refused_shader_libs(self.root/'none', 'fake 1'), frozenset())

    def test_no_recorded_variants(self):
        for p in self.variants.iterdir():
            p.unlink()
        self.build()
        self.assertEqual(json.loads((self.tree/'build/shader-libs/variants-v143.json').read_text()), [])

    def test_tk2_compiles_player_and_archive_variants_with_ns2_flags(self):
        seed = self.tree/'build/shader-seed/tk2'; seed.mkdir(parents=True)
        (seed/'a_b.metal').write_text('// tk2 startup shader')
        self.assertEqual(build_app.variant_folder('tk2').parts[-4:],
                         ('MacNativeGames', 'TOTK2', 'shader-cache', 'rt-totk-native-v9-unverified', 'variants')[-4:])
        self.assertEqual(build_app.variant_folder('tk2').parts[-4], 'TOTK2')
        archive_variants = self.tree/'build/mac-pipelines/tk2/cache/variants'; archive_variants.mkdir(parents=True)
        deep_text = '// deep tk2 patched variant\n' + '{' * 260 + '}' * 260
        deep_digest = hashlib.sha256(deep_text.encode()).hexdigest()
        (archive_variants/f'{deep_digest}.metal').write_text(deep_text)
        # duplicate of self.good in both folders is compiled once and listed once
        (archive_variants/f'{self.good}.metal').write_text('// patched variant')
        (archive_variants/('1'*64+'.metal')).write_text('// bad digest skipped')
        calls = {}

        def fake_metal(args, **kwargs):
            src = Path(args[-1])
            calls[src.stem] = list(args)
            Path(args[args.index('-o') + 1]).write_bytes(src.read_bytes())
            return build_app.subprocess.CompletedProcess(args, 0, stdout='', stderr='')

        with patch.object(build_app, 'metal_compiler', return_value=('metal', 'fake 1', dict(os.environ))), \
                patch.object(build_app, 'variant_folder', return_value=self.variants) as vf, \
                patch.object(build_app, 'say'), \
                patch.object(build_app.subprocess, 'run', side_effect=fake_metal):
            build_app.step_shader_libs(self.tree, self.logs, version='tk2')
        vf.assert_called_once_with('tk2')
        libs = self.tree/'build/shader-libs'
        self.assertIn('-fbracket-depth=1024', calls[deep_digest])
        self.assertNotIn('-fbracket-depth=1024', calls[self.good])
        self.assertEqual(json.loads((libs/'variants-tk2.json').read_text()), sorted([self.good, deep_digest]))
        startup = hashlib.sha256(b'// tk2 startup shader').hexdigest()
        bundled = build_app.shader_libs_of(self.tree, 'tk2', {'files': {'a_b.metal': startup}})
        self.assertEqual([p.name for p in bundled],
                         [f'{startup}.metallib', *(f'{d}.metallib' for d in sorted([self.good, deep_digest]))])

    def test_ns1_does_not_scan_mac_pipelines_variants(self):
        archive_variants = self.tree/'build/mac-pipelines/v143/cache/variants'; archive_variants.mkdir(parents=True)
        extra_text = '// mac-pipelines variant should stay NS2-only'
        extra_digest = hashlib.sha256(extra_text.encode()).hexdigest()
        (archive_variants/f'{extra_digest}.metal').write_text(extra_text)
        self.build()
        libs = self.tree/'build/shader-libs'
        self.assertFalse((libs/f'{extra_digest}.metallib').exists())
        self.assertEqual(json.loads((libs/'variants-v143.json').read_text()), [self.good])

    def test_variant_sources_in_ignores_non_regular_entries_and_surfaces_permission_errors(self):
        folder = self.root/'weird-variants'; folder.mkdir()
        valid_text = '// regular file'
        valid_digest = hashlib.sha256(valid_text.encode()).hexdigest()
        (folder/f'{valid_digest}.metal').write_text(valid_text)
        (folder/('a' * 64 + '.metal')).mkdir()                                  # directory with .metal suffix
        (folder/('b' * 64 + '.metal')).symlink_to(folder/'does-not-exist.metal')  # broken symlink
        self.assertEqual(build_app.variant_sources_in(folder), [folder/f'{valid_digest}.metal'])
        self.assertEqual(build_app.variant_sources_in(self.root/'missing-folder'), [])
        with patch.object(Path, 'iterdir', side_effect=PermissionError('denied')):
            with self.assertRaises(PermissionError):
                build_app.variant_sources_in(folder)
        # Per-entry stat() PermissionError must not be swallowed (Python 3.14 Path.is_file() swallows it).
        with patch.object(Path, 'stat', side_effect=PermissionError('stat denied')):
            with self.assertRaises(PermissionError):
                build_app.variant_sources_in(folder)

    def test_tk2_cold_build_then_update_picks_up_archive_variants(self):
        # First clean build: mac_pipelines runs after step_shader_libs, so archive/variants is empty on pass 1.
        seed = self.tree/'build/shader-seed/tk2'; seed.mkdir(parents=True)
        (seed/'a_b.metal').write_text('// tk2 startup shader')
        empty_player = self.root/'empty-player-variants'; empty_player.mkdir()
        with patch.object(build_app, 'metal_compiler', return_value=(str(self.compiler), 'fake 1', dict(os.environ))), \
                patch.object(build_app, 'variant_folder', return_value=empty_player), patch.object(build_app, 'say'):
            build_app.step_shader_libs(self.tree, self.logs, version='tk2')
        libs = self.tree/'build/shader-libs'
        self.assertEqual(json.loads((libs/'variants-tk2.json').read_text()), [])
        # mac_pipelines then records a patched variant during packaging; the next build or update_runtime --shader-libs picks it up.
        archive_variants = self.tree/'build/mac-pipelines/tk2/cache/variants'; archive_variants.mkdir(parents=True)
        recorded = '// recorded by mac_pipelines'
        rec_digest = hashlib.sha256(recorded.encode()).hexdigest()
        (archive_variants/f'{rec_digest}.metal').write_text(recorded)
        with patch.object(build_app, 'metal_compiler', return_value=(str(self.compiler), 'fake 1', dict(os.environ))), \
                patch.object(build_app, 'variant_folder', return_value=empty_player), patch.object(build_app, 'say'):
            build_app.step_shader_libs(self.tree, self.logs, version='tk2', required=True)
        self.assertTrue((libs/f'{rec_digest}.metallib').is_file())
        self.assertEqual(json.loads((libs/'variants-tk2.json').read_text()), [rec_digest])


class AnotherGamesSeed(unittest.TestCase):
    """Another game's packaging takes the same step for its own seed (Animal Crossing, 2026-12-12: its app carried no
    library, so the game compiled 801 shaders from source at the start): the seed's own folder, none of Tears of the
    Kingdom's patched variants, and the progress line under the caller's own stage (tools/builder/progress.py reads
    'i/N word:' lines as the build's stages)."""
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        self.tree, self.logs = root/'native', root/'logs'
        self.seed = self.tree/'build/shader-seed'; self.seed.mkdir(parents=True)
        (self.seed/'a_b.metal').write_text('// acnh shader')
        (self.seed/'a_b.json').write_text('{}')
        compiler = root/'metal'
        compiler.write_text('#!/bin/sh\nwhile [ "$1" != "-o" ]; do shift; done\ncp "$3" "$2"\n')
        compiler.chmod(compiler.stat().st_mode | stat.S_IEXEC)
        self.compiler = compiler

    def test_its_seed_folder_without_patched_variants_under_its_stage(self):
        said = []
        with patch.object(build_app, 'metal_compiler', return_value=(str(self.compiler), 'fake 1', dict(os.environ))), \
                patch.object(build_app, 'variant_sources', side_effect=AssertionError('not a Zelda seed')), \
                patch.object(build_app, 'say', said.append):
            build_app.step_shader_libs(self.tree, self.logs, version='acnh', seed=self.seed, patched_variants=False,
                                       stage='6/7 shaders')
        libs = self.tree/'build/shader-libs'
        digest = hashlib.sha256(b'// acnh shader').hexdigest()
        self.assertEqual((libs/f'{digest}.metallib').read_text(), '// acnh shader')
        self.assertEqual(sorted(p.name for p in libs.iterdir()), sorted([f'{digest}.metallib', 'compiler.txt',
                                                                          build_app.REFUSED_LIBS]))
        self.assertTrue(said and all(line.startswith('6/7 shaders: ') for line in said), said)


class NoMetalCompiler(unittest.TestCase):
    """Without Apple's offline compiler (the command line tools have none) the libraries cannot be made. An update that
    is there only to make them (update_runtime.py --shader-libs) stops and says how to get one; a build goes on with a
    warning (an app once went on quietly, with libraries for 1,890 of the 17,884 shaders its warm-up loads)."""
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tree, self.logs = Path(tmp.name)/'tree', Path(tmp.name)/'logs'
        (self.tree/'build/shader-seed/v143').mkdir(parents=True)
        (self.tree/'build/shader-seed/v143/a_b.metal').write_text('// startup shader')

    def test_required_is_an_error_naming_the_toolchain(self):
        with patch.object(build_app, 'metal_compiler', return_value=None), patch.object(build_app, 'say'):
            with self.assertRaises(build_app.BuildError) as raised:
                build_app.step_shader_libs(self.tree, self.logs, version='v143', required=True)
        self.assertIn('MetalToolchain', str(raised.exception))
        self.assertIn('DEVELOPER_DIR=', str(raised.exception))
        self.assertFalse((self.tree/'build/shader-libs').exists())

    def test_a_build_without_it_still_goes_on_and_says_so(self):
        said = []
        with patch.object(build_app, 'metal_compiler', return_value=None), patch.object(build_app, 'say', said.append):
            build_app.step_shader_libs(self.tree, self.logs, version='v143')
        self.assertTrue(any('WARNING: no Metal toolchain' in line for line in said), said)


class Botw2VariantLibs(unittest.TestCase):
    """Breath of the Wild NS2 (bw2) precompiles recorded patched shader variants (fbread tile-read, border-color,
    missing varyings, etc.) from both the player's BotW2 shader cache and the packaging pipeline-archive cache's
    variants/ folder, with canonical DMSH_CHAIN lookup and content-hashed shader bundle stamps."""
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.tree, self.logs = self.root/'tree', self.root/'logs'
        seed = self.tree/'build/shader-seed/bw2'; seed.mkdir(parents=True)
        (seed/'a_b.metal').write_text('// bw2 startup shader')
        self.player_variants = self.root/'player-variants'; self.player_variants.mkdir()
        self.archive_variants = self.tree/'build/mac-pipelines/bw2/cache/variants'; self.archive_variants.mkdir(parents=True)
        self.compiler = self.root/'metal'
        self.flags_log = self.root/'flags.log'
        self.compiler.write_text(f'#!/bin/sh\necho "$@" >> "{self.flags_log}"\nwhile [ "$1" != "-o" ]; do shift; done\ncp "$3" "$2"\n')
        self.compiler.chmod(self.compiler.stat().st_mode | stat.S_IEXEC)

    def put(self, folder, text, name=None):
        digest = hashlib.sha256(text.encode()).hexdigest()
        (folder/f'{name or digest}.metal').write_text(text)
        return digest

    def test_bw2_variant_folder_targets_botw2_cache(self):
        chain = build_app.shader_chain()
        folder = build_app.variant_folder('bw2')
        self.assertEqual(folder.parts[-5:], ('MacNativeGames', 'BotW2', 'shader-cache', f'rt-{chain}', 'variants'))
        # build_app.py reads the chain canonically from dmsh_chain.h instead of duplicating hardcoded chain strings.
        source = (Path(build_app.__file__)).read_text()
        self.assertNotIn('totk-native-v9-unverified', source)

    def test_shader_bundle_invalidates_when_variant_library_bytes_change(self):
        digest = self.put(self.archive_variants, '// variant')
        with patch.object(build_app, 'metal_compiler', return_value=(str(self.compiler), 'fake 1', dict(os.environ))), \
                patch.object(build_app, 'variant_folder', return_value=self.player_variants), patch.object(build_app, 'say'):
            build_app.step_shader_libs(self.tree, self.logs, version='bw2')
        startup = hashlib.sha256(b'// bw2 startup shader').hexdigest()
        report = {'version': 'bw2', 'chain': build_app.shader_chain(), 'shaders': 2000, 'files': {'a_b.metal': startup}}
        bundle = self.tree/'build/shader-bundles/ShaderData-bw2.bundle'
        def fake_seal(b, seed, libs, version, logs, bundle_id):
            (b/'Contents/_CodeSignature').mkdir(parents=True, exist_ok=True)
            (b/'Contents/_CodeSignature/CodeResources').write_bytes(b'sig')
            return b
        with patch.object(build_app, 'check_seed', return_value=report), \
                patch.object(build_app, 'seal_shader_bundle', side_effect=fake_seal) as seal, \
                patch.object(build_app, 'say'):
            build_app.shader_bundle(self.tree, 'bw2', self.logs, game='bw2')
            build_app.shader_bundle(self.tree, 'bw2', self.logs, game='bw2')
            self.assertEqual(seal.call_count, 1)
            (self.tree/f'build/shader-libs/{digest}.metallib').write_bytes(b'recompiled variant bytes')
            build_app.shader_bundle(self.tree, 'bw2', self.logs, game='bw2')
            self.assertEqual(seal.call_count, 2)

    def test_bw2_compiles_player_and_archive_variants_deduped_with_deep_flags(self):
        played = self.put(self.player_variants, '// fbread variant from play')
        shared = self.put(self.player_variants, '// shared border variant')
        self.put(self.archive_variants, '// shared border variant')   # duplicate across both folders
        deep_text = '// deep fbread variant\n' + '{' * 260 + '}' * 260
        archived = self.put(self.archive_variants, deep_text)
        self.put(self.archive_variants, '// bad hash', name='0' * 64)
        with patch.object(build_app, 'metal_compiler', return_value=(str(self.compiler), 'fake 1', dict(os.environ))), \
                patch.object(build_app, 'variant_folder', return_value=self.player_variants), patch.object(build_app, 'say'):
            build_app.step_shader_libs(self.tree, self.logs, version='bw2')
        libs = self.tree/'build/shader-libs'
        expected = sorted([played, shared, archived])
        self.assertEqual(json.loads((libs/'variants-bw2.json').read_text()), expected)
        for digest in expected:
            self.assertTrue((libs/f'{digest}.metallib').is_file())
        self.assertFalse((libs/('0'*64+'.metallib')).exists())
        startup = hashlib.sha256(b'// bw2 startup shader').hexdigest()
        bundled = build_app.shader_libs_of(self.tree, 'bw2', {'files': {'a_b.metal': startup}})
        self.assertEqual([p.name for p in bundled], [f'{startup}.metallib', *(f'{d}.metallib' for d in expected)])
        invocations = self.flags_log.read_text().splitlines()
        deep_cmd = [line for line in invocations if f'{archived}.metal' in line]
        self.assertEqual(len(deep_cmd), 1)
        self.assertIn('-fbracket-depth=1024', deep_cmd[0])


if __name__ == '__main__':
    unittest.main()
