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


if __name__ == '__main__':
    unittest.main()
