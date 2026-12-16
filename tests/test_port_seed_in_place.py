"""The ports that share shared/third_party/d2r_gfx/gfx/nvn/totk_shader_seed_ports.h read a seed inside a signed app where it
is, as Tears of the Kingdom does (games/totk totk_shader_seed.h totk_seed_sealed, totk_shader_rt.m totk_rt_file; user
2026-12-09: "必须和 塞尔达 统一"). Mario Kart 8 Deluxe's first start spent 29 s checking and cloning its 90,997 seed files
(scratch/runs/2026-12/mk8dx-app/first-start-1: 33.9 s to 63.0 s), Zelda's none.

The shared header reads in place only for a runtime that defines TOTK_SEED_OVERLAY before including it: such a runtime
takes the seed's files from the seed folder (totk_rt_file) and joins the seed's variant indexes with the cache's, the
seed's rows first. A runtime without it would be told "available, nothing imported" and find an empty cache, so the
games whose runtime has not been ported yet keep the import; NOT_YET lists them and must only shrink."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from test_shader_variant_order import PROGRAM, function
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

ROOT = Path(__file__).resolve().parents[1]
PORTS_HEADER = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/totk_shader_seed_ports.h'
NVN = 'third_party/d2r_gfx/gfx/nvn'
# The games sharing the ports' seed header whose runtime still imports the seed (no TOTK_SEED_OVERLAY yet). Port one as
# Mario Kart 8 Deluxe's (its totk_shader_rt.m: totk_rt_file, totk_variants_join, the sealed lookup; its nvn_mtl.m: every
# read of the cache through totk_rt_file / totk_rt_exists / totk_rt_read / totk_rt_list), test it in its game, then take
# it off this list.
NOT_YET = {'pla'}   # its runtime is another branch of the code (183 lines apart): ported by hand

PROBE = '''#import "totk_shader_seed.h"
int main(int argc, const char **argv) { @autoreleasepool {
 NSError *error = nil; NSDictionary *r = nil;
 if (argc == 4 && !strcmp(argv[1], "--fill")) r = totk_fill_import(@(argv[2]), @(argv[3]));   /* as test_shader_seed's probe */
 else if (argc == 3) r = totk_seed_import(@(argv[1]), @(argv[2]), &error);
 else return 2;
 if (!r) { fprintf(stderr, "%s\\n", error.localizedDescription.UTF8String); return 1; }
 NSData *d = [NSJSONSerialization dataWithJSONObject:r options:0 error:nil];
 puts([[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding].UTF8String); return 0;
} }
'''


def family():
    """game -> its nvn folder, for every game whose totk_shader_seed.h is the ports' shared header."""
    out = {}
    for link in sorted(ROOT.glob(f'games/*/{NVN}/totk_shader_seed.h')):
        if link.is_symlink() and link.resolve() == PORTS_HEADER.resolve():
            out[link.parents[len(Path(NVN).parts)].name] = link.parent
    return out


def overlay(nvn):
    return '#define TOTK_SEED_OVERLAY 1' in game_text((nvn / 'totk_shader_rt.m'))


class SharedHeaderReadsInPlace(unittest.TestCase):
    """The shared header itself: a seed inside a signed .app is read in place for an overlay runtime, imported otherwise."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        root = Path(cls.tmp.name)
        nvn = family()['mk8dx']
        cls.chain = re.search(r'#define DMSH_CHAIN "([^"]+)"', game_text((nvn / 'dmsh_chain.h'))).group(1)
        (root / 'probe.m').write_text(PROBE)
        cls.binaries = {}
        for name, defines in (('overlay', ['-DTOTK_SEED_OVERLAY=1']), ('import', [])):
            exe = root / name
            built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                                    *defines, '-I' + str(nvn), str(root / 'probe.m'), '-framework', 'Foundation', '-o', str(exe)],
                                   capture_output=True, text=True)
            if built.returncode:
                raise AssertionError(built.stderr)
            cls.binaries[name] = exe

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def fixture(self, root):
        source, cache = root / 'shader-seed', root / 'cache'
        source.mkdir(parents=True); cache.mkdir()
        key, variant = 'a' * 64, 'a' * 64 + '-' + 'b' * 12
        files = {variant + '_b.metal': b'// synthetic shader', variant + '_b.json': b'{}',
                 key + '.variants': json.dumps([dict(variant=variant, deps={})]).encode(),
                 'pso_manifest.tsv': ('S\t' + variant + '_b\t0\n').encode()}
        for name, data in files.items():
            (source / name).write_bytes(data)
        manifest = dict(schema=1, chain=self.chain, shaders=1, files={n: hashlib.sha256(d).hexdigest() for n, d in files.items()})
        (source / 'seed-manifest.json').write_text(json.dumps(manifest))
        return source, cache, set(files)

    def signed_app(self, root):
        app = root / 'Mario Kart 8 Deluxe.app'
        (app / 'Contents/_CodeSignature').mkdir(parents=True)
        (app / 'Contents/_CodeSignature/CodeResources').write_text('seal')
        return app

    def run_probe(self, kind, source, cache, extra=None):
        env = {k: v for k, v in os.environ.items() if k != 'TOTK_SHADER_SEED_IN_PLACE'} | (extra or {})
        r = subprocess.run([str(self.binaries[kind]), str(source), str(cache)], capture_output=True, text=True, env=env)
        self.assertEqual(r.returncode, 0, r.stderr)
        return json.loads(r.stdout)

    def test_a_seed_inside_a_signed_app_is_neither_hashed_nor_copied(self):
        with tempfile.TemporaryDirectory() as folder:
            app = self.signed_app(Path(folder))
            source, cache, names = self.fixture(app / 'Contents/Resources/game/build')
            (source / ('a' * 64 + '-' + 'b' * 12 + '_b.metal')).write_text('changed after packaging')   # a check would refuse it; the seal covers it
            r = self.run_probe('overlay', source, cache)
            self.assertTrue(r['sealed'])
            self.assertEqual(r['imported_files'], 0)
            self.assertEqual(set(r['overlay']), names)
            self.assertEqual(list(cache.iterdir()), [])

    def test_the_seed_reached_through_a_link_into_a_signed_bundle_is_read_in_place(self):
        # the app's build/shader-seed is a link into Contents/Helpers/ShaderData-<version>.bundle (tools/port_app)
        with tempfile.TemporaryDirectory() as folder:
            app = self.signed_app(Path(folder))
            source, cache, names = self.fixture(app / 'Contents/Helpers/ShaderData-v1507328.bundle/Contents/Resources')
            build = app / 'Contents/Resources/game/build'; build.mkdir(parents=True)
            (build / 'shader-seed').symlink_to(os.path.relpath(source, build))
            r = self.run_probe('overlay', build / 'shader-seed', cache)
            self.assertTrue(r['sealed'])
            self.assertEqual(set(r['overlay']), names)
            self.assertEqual(list(cache.iterdir()), [])

    def test_outside_a_signed_app_or_turned_off_the_seed_is_checked_and_imported(self):
        with tempfile.TemporaryDirectory() as folder:
            app = self.signed_app(Path(folder))
            source, cache, _ = self.fixture(app / 'Contents/Resources/game/build')
            r = self.run_probe('overlay', source, cache, {'TOTK_SHADER_SEED_IN_PLACE': '0'})
            self.assertFalse(r.get('sealed'))
            self.assertGreater(r['imported_files'], 0)
            shutil.rmtree(cache); cache.mkdir()
            (app / 'Contents/_CodeSignature/CodeResources').unlink()   # not signed: checked and imported
            r = self.run_probe('overlay', source, cache)
            self.assertFalse(r.get('sealed'))
            self.assertGreater(r['imported_files'], 0)
        with tempfile.TemporaryDirectory() as folder:   # a work folder (packaging's pipeline archive runs there)
            source, cache, _ = self.fixture(Path(folder) / 'work/build')
            self.assertGreater(self.run_probe('overlay', source, cache)['imported_files'], 0)

    def test_a_runtime_without_the_overlay_still_gets_the_seed_imported(self):
        with tempfile.TemporaryDirectory() as folder:
            app = self.signed_app(Path(folder))
            source, cache, names = self.fixture(app / 'Contents/Resources/game/build')
            r = self.run_probe('import', source, cache)
            self.assertFalse(r.get('sealed'))
            self.assertNotIn('overlay', r)
            self.assertGreater(r['imported_files'], 0)
            self.assertTrue(names <= {p.name for p in cache.iterdir()})


class PortsSeedInPlace(unittest.TestCase):
    """Each runtime that turns the overlay on reads every seed file through it; the others are the listed ones."""

    def test_the_family_is_as_listed(self):
        games = family()
        self.assertGreaterEqual(len(games), 7)
        without = {g for g, nvn in games.items() if not overlay(nvn)}
        self.assertEqual(without, NOT_YET, 'a game ported to the seed read in place comes off NOT_YET; a new one '
                         'sharing the header reads in place as Mario Kart 8 Deluxe does')
        self.assertTrue({'mk8dx', 'odyssey'} <= set(games) - without)

    def test_an_overlay_runtime_takes_seed_files_from_the_seed(self):
        for game, nvn in family().items():
            if not overlay(nvn):
                continue
            with self.subTest(game=game):
                rt = game_text((nvn / 'totk_shader_rt.m'))
                self.assertLess(rt.index('#define TOTK_SEED_OVERLAY 1'), rt.index('#include "totk_shader_seed.h"'))
                self.assertIn('NSString *totk_rt_file(NSString *name) {', rt)
                self.assertIn('g_seed_dir = source; g_seed_names = [NSSet setWithArray:seed[@"overlay"]];', rt)
                body = function(rt, 'static NSMutableArray *variants_of(NSString *shader) {')
                self.assertIn('totk_variants_join(variants_file([g_seed_dir stringByAppendingPathComponent:seedIndex]), v)', body)
                # the lookup takes a sealed seed's variant without reading its source, except a kernel needing shared memory
                self.assertIn('(!need_shared && g_seed_sealed && [g_seed_names containsObject:msl_name] && !seed_broken(msl_name))', rt)
                self.assertIn('totk_rt_text(totk_rt_file(msl_name))', rt)
                # a variant the seed also names, translated again, is read from the cache from then on
                self.assertIn('BOOL existed = totk_rt_exists(totk_rt_file(msl_name));', rt)
                self.assertIn('if ([g_seed_names containsObject:msl_name]) { seed_mark_broken(msl_name);', rt)
                mtl = game_text((nvn / 'nvn_mtl.m'))
                direct = [line.strip() for line in mtl.splitlines() if 'totk_rt_dir()' in line and 'pso_collected.tsv' not in line]
                self.assertEqual(direct, [], 'a file of the cache is read through totk_rt_file (the seed may hold it)')
                self.assertNotIn('cache_names(', mtl)
                self.assertIn('NSString *rt_src = totk_rt_file([pc stringByAppendingString:@".metal"]);', mtl)

    def test_the_seed_rows_come_first(self):
        for game, nvn in family().items():
            if not overlay(nvn):
                continue
            with self.subTest(game=game):
                source = game_text((nvn / 'totk_shader_rt.m'))
                program = PROGRAM % function(source, 'static NSArray *totk_variants_join(NSArray *seed, NSArray *cache)')
                with tempfile.TemporaryDirectory() as folder:
                    src, exe = Path(folder) / 'join.m', Path(folder) / 'join'
                    src.write_text(program)
                    built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-framework', 'Foundation', str(src), '-o', str(exe)],
                                           capture_output=True, text=True)
                    self.assertEqual(built.returncode, 0, built.stderr)
                    ran = subprocess.run([str(exe)], capture_output=True, text=True)
                self.assertEqual(ran.stdout.strip(), 'OK', ran.stdout + ran.stderr)


if __name__ == '__main__':
    unittest.main()
