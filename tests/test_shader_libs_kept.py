"""A startup shader library is compiled once and then kept: another Metal compiler on the Mac does not compile the
libraries again, only other compile options do (they change what the code does), the same as the translator that wrote
their source is never upgraded day to day (user 2026-12-13: "ns1游戏的翻译器不允许升级 为什么要重新编译着色器？？？").

A new compiler changes only a library's bytes, and new bytes make every pipeline archive entry made with the old ones
miss. Breath of the Wild 1.9's update at 19:45 that day added one shader and compiled all 15,500 libraries again
(5.5 min) because the Mac's compiler had gone from 32023.883 to 32023.922.4; the app's archive was then made again (93 s)
and the player's own archive missed at the next start. Libraries of the old compiler work: the Tears of the Kingdom copy
on /Volumes/mac-win made its pipelines from 28,058 libraries of 32023.864 on macOS 27.2.1 the same day.

Covers every Zelda path that compiles them: build_app.step_shader_libs (Tears of the Kingdom, Breath of the Wild),
games/totk/scripts/build_shader_libs.py, games/oot/scripts/build_shader_libs.py, games/eow/scripts/build_shader_libs.py.
"""
import contextlib
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build_app  # noqa: E402

OLD, NEW = 'Apple metal version 1 (metalfe-1.1)', 'Apple metal version 2 (metalfe-2.2)'
KEPT = b'compiled by the old compiler'


def load(relative, name):
    spec = importlib.util.spec_from_file_location(name, ROOT/relative)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


class FakeMetal:
    """subprocess.run for `metal ... -o <out> <source>` (and `metal --version`): records the sources it compiles."""
    def __init__(self, version):
        self.version, self.compiled = version, []

    def __call__(self, args, **kwargs):
        args = [str(a) for a in args]
        if '--version' in args:
            return subprocess.CompletedProcess(args, 0, stdout=self.version + '\n', stderr='')
        self.compiled.append(Path(args[-1]).name)
        Path(args[args.index('-o') + 1]).write_bytes(b'compiled now')
        return subprocess.CompletedProcess(args, 0, stdout='', stderr='')


class Folder(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='mng-libs-kept-')
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def sources(self, folder):
        folder.mkdir(parents=True, exist_ok=True)
        (folder/'aaaa_b.metal').write_text('kernel void a() {}\n')
        (folder/'bbbb_b.metal').write_text('kernel void b() {}\n')
        return folder/'aaaa_b.metal', folder/'bbbb_b.metal'

    def old_libraries(self, libs, a, options):
        """A folder the old compiler made: a's library, compiler.txt naming that compiler and `options`."""
        libs.mkdir(parents=True, exist_ok=True)
        (libs/f'{sha(a)}.metallib').write_bytes(KEPT)
        (libs/'compiler.txt').write_text(' '.join([OLD, *options]))
        return libs/f'{sha(a)}.metallib'


class BuildApp(Folder):
    """Tears of the Kingdom and Breath of the Wild: build_app.step_shader_libs."""
    def step(self, tree, said):
        metal = FakeMetal(NEW)
        with mock.patch.object(build_app, 'metal_compiler', return_value=('metal', NEW, None)), \
                mock.patch.object(build_app, 'variant_sources', return_value=[]), \
                mock.patch.object(build_app, 'say', side_effect=lambda *a, **k: said.append(' '.join(map(str, a)))), \
                mock.patch.object(build_app.subprocess, 'run', side_effect=metal):
            build_app.step_shader_libs(tree, tree/'logs', version='v143')
        return metal.compiled

    def test_another_compiler_keeps_the_libraries(self):
        tree = self.root/'work'
        a, b = self.sources(tree/'build/shader-seed/v143')
        lib = self.old_libraries(tree/'build/shader-libs', a, build_app.METAL_FLAGS)
        said = []
        self.assertEqual(self.step(tree, said), ['bbbb_b.metal'])
        self.assertEqual(lib.read_bytes(), KEPT)
        self.assertTrue((tree/f'build/shader-libs/{sha(b)}.metallib').is_file())
        self.assertTrue(any('kept' in s for s in said), said)
        self.assertEqual((tree/'build/shader-libs/compiler.txt').read_text(), ' '.join([NEW, *build_app.METAL_FLAGS]))
        self.assertEqual(self.step(tree, said), [])   # and the next run compiles nothing

    def test_other_options_compile_them_all_again(self):
        tree = self.root/'work'
        a, _ = self.sources(tree/'build/shader-seed/v143')
        lib = self.old_libraries(tree/'build/shader-libs', a, ['-fmetal-math-mode=fast'])
        said = []
        self.assertEqual(sorted(self.step(tree, said)), ['aaaa_b.metal', 'bbbb_b.metal'])
        self.assertEqual(lib.read_bytes(), b'compiled now')
        self.assertTrue(any('options' in s for s in said), said)


class TotkScript(Folder):
    """games/totk/scripts/build_shader_libs.py (the work folder's libraries of a seed)."""
    def run_tool(self, cache, out):
        tool = load('games/totk/scripts/build_shader_libs.py', 'totk_build_shader_libs')
        metal, printed = FakeMetal(NEW), []
        with mock.patch.object(tool, 'metal_compiler', return_value=('metal', NEW, None)), \
                mock.patch.object(tool.subprocess, 'run', side_effect=metal), \
                mock.patch('builtins.print', side_effect=lambda *a, **k: printed.append(' '.join(map(str, a)))), \
                mock.patch.object(sys, 'argv', ['build_shader_libs.py', '--cache', str(cache), '--out', str(out)]):
            with self.assertRaises(SystemExit) as done:
                tool.main()
        self.assertEqual(done.exception.code, 0)
        return metal.compiled, printed

    def test_another_compiler_keeps_the_libraries(self):
        a, _ = self.sources(self.root/'cache')
        lib = self.old_libraries(self.root/'out', a, build_app.METAL_FLAGS)
        compiled, printed = self.run_tool(self.root/'cache', self.root/'out')
        self.assertEqual(compiled, ['bbbb_b.metal'])
        self.assertEqual(lib.read_bytes(), KEPT)
        self.assertTrue(any('kept' in p for p in printed), printed)

    def test_other_options_compile_them_all_again(self):
        a, _ = self.sources(self.root/'cache')
        lib = self.old_libraries(self.root/'out', a, ['-fmetal-math-mode=fast'])
        compiled, _ = self.run_tool(self.root/'cache', self.root/'out')
        self.assertEqual(sorted(compiled), ['aaaa_b.metal', 'bbbb_b.metal'])
        self.assertEqual(lib.read_bytes(), b'compiled now')


class OotScript(Folder):
    """games/oot/scripts/build_shader_libs.py: its libraries-manifest.json has to keep them too (build.py packs only
    what the manifest lists)."""
    def run_tool(self, cache, out):
        tool = load('games/oot/scripts/build_shader_libs.py', 'oot_build_shader_libs')
        metal = FakeMetal(NEW)
        with mock.patch.object(tool, 'metal_compiler', return_value=('metal', NEW, {})), \
                mock.patch.object(tool, 'GameSlot', return_value=contextlib.nullcontext()), \
                mock.patch.object(tool.subprocess, 'run', side_effect=metal), mock.patch('builtins.print'), \
                mock.patch.object(sys, 'argv', ['build_shader_libs.py', '--cache', str(cache), '--out', str(out)]):
            with self.assertRaises(SystemExit) as done:
                tool.main()
        self.assertEqual(done.exception.code, 0)
        return tool, metal.compiled

    def oot_folder(self, options):
        tool = load('games/oot/scripts/build_shader_libs.py', 'oot_build_shader_libs')
        a, b = self.sources(self.root/'cache')
        lib = self.old_libraries(self.root/'out', a, options or tool.METAL_FLAGS)
        identity = (self.root/'out/compiler.txt').read_text()
        (self.root/'out/libraries-manifest.json').write_text(json.dumps(dict(
            schema=1, compiler=identity, complete=True, sources={a.name: sha(a)}, files={lib.name: sha(lib)})))
        return a, b, lib

    def test_another_compiler_keeps_the_libraries(self):
        a, b, lib = self.oot_folder(None)
        tool, compiled = self.run_tool(self.root/'cache', self.root/'out')
        self.assertEqual(compiled, ['bbbb_b.metal'])
        self.assertEqual(lib.read_bytes(), KEPT)
        manifest = json.loads((self.root/'out/libraries-manifest.json').read_text())
        self.assertTrue(manifest['complete'])
        self.assertEqual(manifest['files'][lib.name], sha(lib))
        self.assertIn(f'{sha(b)}.metallib', manifest['files'])
        self.assertEqual([p.name for p in self.root.glob('out.previous-*')], [])   # nothing thrown away

    def test_other_options_compile_them_all_again(self):
        a, b, lib = self.oot_folder(['-fmetal-math-mode=fast'])
        _, compiled = self.run_tool(self.root/'cache', self.root/'out')
        self.assertEqual(sorted(compiled), ['aaaa_b.metal', 'bbbb_b.metal'])


class EowScript(Folder):
    """games/eow/scripts/build_shader_libs.py: the seed's libraries (staged, then swapped in), --check, after play."""
    def seed(self):
        seed = self.root/'build/shader-seed'
        a, b = self.sources(seed)
        (seed/'seed-manifest.json').write_text(json.dumps({'files': {a.name: sha(a), b.name: sha(b)}}))
        return seed, a, b

    def test_another_compiler_keeps_the_seed_libraries(self):
        tool = load('games/eow/scripts/build_shader_libs.py', 'eow_build_shader_libs')
        seed, a, b = self.seed()
        libs = self.root/'build/shader-libs'
        lib = self.old_libraries(libs, a, tool.FLAGS)
        (libs/'flags.txt').write_text(' '.join(tool.FLAGS) + '\n')
        metal = FakeMetal(NEW)
        with mock.patch.object(tool.subprocess, 'run', side_effect=metal), mock.patch('builtins.print'):
            staging, count = tool.stage_seed_libs(libs, seed, 1, 'metal')
        self.assertEqual((count, metal.compiled), (2, ['bbbb_b.metal']))
        self.assertEqual((staging/lib.name).read_bytes(), KEPT)

    def test_check_does_not_fail_a_folder_of_another_compiler(self):
        tool = load('games/eow/scripts/build_shader_libs.py', 'eow_build_shader_libs')
        seed, a, b = self.seed()
        libs = self.root/'build/shader-libs'
        self.old_libraries(libs, a, tool.FLAGS)
        (libs/f'{sha(b)}.metallib').write_bytes(KEPT)
        (libs/'flags.txt').write_text(' '.join(tool.FLAGS) + '\n')
        (libs/'seed.txt').write_text(f'{sha(seed/"seed-manifest.json")} 2\n')
        printed = []
        with mock.patch.object(tool.subprocess, 'run', side_effect=FakeMetal(NEW)), \
                mock.patch('builtins.print', side_effect=lambda *a, **k: printed.append(' '.join(map(str, a)))):
            tool.check(self.root/'build', 'metal')   # exits 1 on a problem
        self.assertTrue(any('serve the seed' in p for p in printed), printed)

    def test_after_play_another_compiler_keeps_the_libraries(self):
        tool = load('games/eow/scripts/build_shader_libs.py', 'eow_build_shader_libs')
        build = self.root/'build'
        cache = build/'shader-cache/rt-x'
        a, _ = self.sources(cache)
        lib = self.old_libraries(build/'shader-libs', a, tool.FLAGS)
        metal = FakeMetal(NEW)
        with mock.patch.object(tool.subprocess, 'run', side_effect=metal), mock.patch('builtins.print'):
            try:
                tool.build_played(build, 1, 'metal')
            except SystemExit as done:
                self.assertIn(done.code, (0, None))
        self.assertEqual(lib.read_bytes(), KEPT)
        self.assertEqual(metal.compiled, ['bbbb_b.metal'])


if __name__ == '__main__':
    unittest.main()
