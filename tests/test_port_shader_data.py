"""tools/port_app/shader_data.py: a port's app carries its shader seed and Metal libraries as a signed bundle of their own
(Contents/Helpers/ShaderData-<version>.bundle, read through build/shader-seed and build/shader-libs), and its seed is
checked against its manifest with the digests recorded for it, as Tears of the Kingdom's build_app.py does (user
2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"). Mario Kart 8 Deluxe's app carried them loose in
Resources/game/build, and its seed was only checked for being there."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.port_app import bundle, shader_data  # noqa: E402

CHAIN = 'chain-test'
VARIANT = 'a' * 64 + '-' + 'b' * 12
BUNDLE_ID = 'org.macnativegames.porttest'


def make_seed(folder, *, record=True):
    folder.mkdir(parents=True)
    files = {VARIANT + '_b.metal': b'// shader', VARIANT + '_b.json': b'{}', 'a' * 64 + '.variants': b'[]'}
    for name, data in files.items():
        (folder / name).write_bytes(data)
    digests = {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}
    (folder / 'seed-manifest.json').write_text(json.dumps({'chain': CHAIN, 'files': digests}))
    if record:
        shader_data.record_verified(folder, digests)
    return digests


def make_libs(folder, count=2):
    folder.mkdir(parents=True)
    libs = []
    for i in range(count):
        lib = folder / f'{i:064x}.metallib'
        lib.write_bytes(b'MTLB' + bytes([i]))
        libs.append(lib)
    return libs


def touch_later(path):
    s = os.stat(path)
    os.utime(path, ns=(s.st_atime_ns, s.st_mtime_ns + 5_000_000_000))


class Temp(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        quiet = mock.patch.object(shader_data, 'say')
        quiet.start()
        self.addCleanup(quiet.stop)


class CheckSeed(Temp):
    """Every file against seed-manifest.json (build_app.check_seed); a file still as recorded is not read again."""

    def reads(self, seed):
        with mock.patch.object(shader_data, 'file_sha256', wraps=shader_data.file_sha256) as hashed:
            shader_data.check_seed(seed, CHAIN)
        return hashed.call_count

    def test_a_recorded_seed_is_not_read(self):
        seed = self.root / 'seed'
        make_seed(seed)
        self.assertEqual(self.reads(seed), 0)

    def test_a_wrong_recorded_digest_is_believed(self):
        # proof the file was not read: build_app.seed_digests trusts the record the same way (test_shader_seed)
        seed = self.root / 'seed'
        make_seed(seed)
        record_path = seed.with_name('seed.verified.json')
        record = json.loads(record_path.read_text())
        record['files'][VARIANT + '_b.metal'][-1] = '0' * 64
        record_path.write_text(json.dumps(record))
        with self.assertRaisesRegex(shader_data.SeedProblem, VARIANT):
            shader_data.check_seed(seed, CHAIN)

    def test_a_changed_file_is_read_and_must_match(self):
        seed = self.root / 'seed'
        make_seed(seed)
        (seed / (VARIANT + '_b.metal')).write_bytes(b'// another shader')
        with self.assertRaisesRegex(shader_data.SeedProblem, 'is not the manifest'):
            shader_data.check_seed(seed, CHAIN)

    def test_a_file_written_again_is_read_once_then_recorded(self):
        # Mario Kart 8 Deluxe's seed tool wrote its 29,690 variant indexes again after recording them (2026-12-09)
        seed = self.root / 'seed'
        make_seed(seed)
        index = seed / ('a' * 64 + '.variants')
        index.write_bytes(index.read_bytes())
        touch_later(index)
        self.assertEqual(self.reads(seed), 1)
        self.assertEqual(self.reads(seed), 0)

    def test_without_a_record_every_file_is_read_once(self):
        seed = self.root / 'seed'
        digests = make_seed(seed, record=False)
        self.assertEqual(self.reads(seed), len(digests))
        self.assertEqual(self.reads(seed), 0)

    def test_the_chain_the_names_and_missing_files(self):
        seed = self.root / 'seed'
        digests = make_seed(seed)
        with self.assertRaisesRegex(shader_data.SeedProblem, 'translation chain'):
            shader_data.check_seed(seed, 'another-chain')
        manifest = seed / 'seed-manifest.json'
        manifest.write_text(json.dumps({'chain': CHAIN, 'files': {**digests, '../outside': '0' * 64}}))
        with self.assertRaisesRegex(shader_data.SeedProblem, 'unsafe'):
            shader_data.check_seed(seed, CHAIN)
        manifest.write_text(json.dumps({'chain': CHAIN, 'files': {**digests, 'b' * 64 + '.variants': '0' * 64}}))
        with self.assertRaises(shader_data.SeedProblem):
            shader_data.check_seed(seed, CHAIN)
        manifest.write_text(json.dumps({'chain': CHAIN, 'files': {}}))
        with self.assertRaisesRegex(shader_data.SeedProblem, 'no files'):
            shader_data.check_seed(seed, CHAIN)

    def test_the_same_record_and_names_as_build_app(self):
        import build_app
        seed = self.root / 'seed'
        make_seed(seed)
        index = seed / ('a' * 64 + '.variants')
        touch_later(index)
        self.assertEqual(shader_data.seed_digests(seed), build_app.seed_digests(seed))
        self.assertEqual(len(shader_data.seed_digests(seed)), 2)
        self.assertEqual(shader_data.SHADER_DATA, build_app.SHADER_DATA)


class ShaderBundle(Temp):
    """Signed once in the work folder and kept while the seed and the libraries are the same (build_app.shader_bundle)."""

    def make(self, seed, libs):
        return shader_data.shader_bundle(seed, libs, self.root / 'work/build/shader-bundles', '4.0.1', BUNDLE_ID,
                                         self.root / 'logs')

    def test_signed_once_and_kept(self):
        seed, libs = self.root / 'seed', make_libs(self.root / 'libs')
        make_seed(seed)
        (seed / 'pipelines-old.mtl4a').write_bytes(b'x')   # an older seed's Mac archive file stays out
        helper = self.make(seed, libs)
        self.assertEqual(helper.name, 'ShaderData-4.0.1.bundle')
        self.assertEqual(subprocess.run(['codesign', '--verify', '--strict', str(helper)], capture_output=True).returncode, 0)
        info = plistlib.loads((helper / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleIdentifier'], f'{BUNDLE_ID}.shaders.4.0.1')
        res = helper / 'Contents/Resources'
        self.assertEqual(sorted(p.name for p in (res / 'shader-seed').iterdir()),
                         sorted(p.name for p in seed.iterdir() if not p.name.startswith('pipelines-')))
        self.assertEqual(sorted(p.name for p in (res / 'shader-libs').iterdir()), [p.name for p in libs])
        inode = os.stat(helper).st_ino
        self.assertEqual(os.stat(self.make(seed, libs)).st_ino, inode, 'the same files: not made again')
        self.assertEqual(list(helper.parent.glob('*.partial-*')), [])

    def test_a_changed_library_or_seed_file_makes_it_again(self):
        seed, libs = self.root / 'seed', make_libs(self.root / 'libs')
        make_seed(seed)
        first = os.stat(self.make(seed, libs)).st_ino
        touch_later(libs[0])   # compiled again (another Metal compiler keeps the name)
        second = os.stat(self.make(seed, libs)).st_ino
        self.assertNotEqual(second, first)
        touch_later(seed / (VARIANT + '_b.json'))
        third = os.stat(self.make(seed, libs)).st_ino
        self.assertNotEqual(third, second)
        stamp = json.loads((self.root / 'work/build/shader-bundles/ShaderData-4.0.1.bundle.json').read_text())
        self.assertEqual(stamp, shader_data.stamp_of(seed, libs))

    def test_a_stopped_packagings_partial_bundle_is_removed(self):
        seed, libs = self.root / 'seed', make_libs(self.root / 'libs')
        make_seed(seed)
        stale = self.root / 'work/build/shader-bundles/ShaderData-4.0.1.bundle.partial-1'
        (stale / 'Contents').mkdir(parents=True)
        self.make(seed, libs)
        self.assertFalse(stale.exists())


class Place(Temp):
    """In the app's Contents/Helpers, read through relative links; the app signed without --deep verifies with it."""

    def app(self):
        app = self.root / 'Port Test.app'
        (app / 'Contents/MacOS').mkdir(parents=True)
        subprocess.run(['xcrun', 'clang', '-x', 'c', '-', '-o', str(app / 'Contents/MacOS/PortTest')],
                       input=b'int main(void) { return 0; }\n', check=True, capture_output=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(
            CFBundleExecutable='PortTest', CFBundleIdentifier=BUNDLE_ID, CFBundleName='Port Test', CFBundlePackageType='APPL',
            CFBundleShortVersionString='1', CFBundleVersion='1')))
        return app

    def test_the_game_reads_it_through_links_inside_the_signed_app(self):
        seed, libs = self.root / 'seed', make_libs(self.root / 'libs')
        make_seed(seed)
        helper = shader_data.shader_bundle(seed, libs, self.root / 'work', '4.0.1', BUNDLE_ID, self.root / 'logs')
        app = self.app()
        build = app / 'Contents/Resources/game/build'
        target = shader_data.place(helper, app, build)
        self.assertEqual(target, app / 'Contents/Helpers/ShaderData-4.0.1.bundle')
        for name in shader_data.SHADER_DATA:
            link = build / name
            self.assertTrue(link.is_symlink())
            self.assertFalse(os.path.isabs(os.readlink(link)), 'relative: the app moves')
            self.assertEqual(link.resolve(), (target / 'Contents/Resources' / name).resolve())
        # the nearest .app above the seed's real path is this app: totk_seed_sealed reads it in place once it is signed
        real = Path(os.path.realpath(build / 'shader-seed'))
        self.assertEqual(next(p for p in real.parents if p.suffix == '.app'), app.resolve())
        self.assertEqual(sorted(p.name for p in (build / 'shader-seed').iterdir()), sorted(p.name for p in seed.iterdir()))
        bundle.sign(app, BUNDLE_ID, deep=False)
        verified = subprocess.run(['codesign', '--verify', '--deep', '--strict', str(app)], capture_output=True, text=True)
        self.assertEqual(verified.returncode, 0, verified.stderr)
        shown = subprocess.run(['codesign', '-dv', str(target)], capture_output=True, text=True).stderr
        self.assertIn(f'Identifier={BUNDLE_ID}.shaders.4.0.1', shown, 'the bundle keeps its own signature')

    def test_without_a_seed_only_the_libraries_are_linked(self):
        libs = make_libs(self.root / 'libs')
        helper = shader_data.shader_bundle(None, libs, self.root / 'work', '4.0.1', BUNDLE_ID, self.root / 'logs')
        build = self.root / 'X.app/Contents/Resources/game/build'
        shader_data.place(helper, self.root / 'X.app', build)
        self.assertTrue((build / 'shader-libs').is_symlink())
        self.assertFalse((build / 'shader-seed').exists() or (build / 'shader-seed').is_symlink())


class OdysseyPackaging(Temp):
    """games/odyssey/scripts/package_native_app.py: the seed checked against its manifest by its recorded digests, then
    the seed and the libraries in a ShaderData bundle, as Mario Kart 8 Deluxe's package_app.py (2026-12-09). Odyssey's app
    carried them loose in Resources/game/build."""

    def load(self, work):
        env = {'ODYSSEY_WORK': str(work), 'ODYSSEY_APP': str(self.root / 'Super Mario Odyssey.app')}
        with mock.patch.dict(os.environ, env):
            spec = importlib.util.spec_from_file_location('odyssey_package_test', ROOT / 'games/odyssey/scripts/package_native_app.py')
            module = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(module)
        return module

    def make_work(self, *, chain=None, seed=True, libs=2):
        work = self.root / 'work'
        package = self.load(work)
        if seed:
            make_seed(work / 'build/shader-seed')
            manifest = work / 'build/shader-seed/seed-manifest.json'
            made = json.loads(manifest.read_text())
            manifest.write_text(json.dumps({**made, 'chain': chain or package.runtime_chain()}))
        made_libs = make_libs(work / 'build/shader-libs', libs) if libs else []
        (work / 'app-assets').mkdir(parents=True)
        (work / 'app-assets/game-version.txt').write_text('1.4.1\n')
        app = self.root / 'Super Mario Odyssey.app.partial'
        game = app / 'Contents/Resources/game'
        game.mkdir(parents=True)
        return package, work, app, game, made_libs

    def test_the_runtime_chain_is_odyssey_s(self):
        package = self.load(self.root / 'work')
        header = (ROOT / 'games/odyssey/third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text()
        self.assertEqual(package.runtime_chain(), re.search(r'#define DMSH_CHAIN "([^"]+)"', header).group(1))

    def test_the_seed_and_libraries_go_to_a_signed_shader_data_bundle(self):
        package, work, app, game, libs = self.make_work()
        self.assertTrue(package.place_shader_data(app, game))
        helper = app / 'Contents/Helpers/ShaderData-1.4.1.bundle'
        verified = subprocess.run(['codesign', '--verify', '--strict', str(helper)], capture_output=True, text=True)
        self.assertEqual(verified.returncode, 0, verified.stderr)
        info = plistlib.loads((helper / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleIdentifier'], 'org.macnativegames.odyssey.shaders.1.4.1')
        for name in ('shader-seed', 'shader-libs'):
            link = game / 'build' / name
            self.assertTrue(link.is_symlink())
            self.assertFalse(os.readlink(link).startswith('/'), 'relative: the app moves')
            self.assertEqual(link.resolve(), (helper / 'Contents/Resources' / name).resolve())
        self.assertEqual(sorted(p.name for p in (game / 'build/shader-libs').iterdir()), sorted(p.name for p in libs))
        self.assertTrue((game / 'build/shader-seed/seed-manifest.json').is_file())
        self.assertTrue((work / 'build/shader-bundles/ShaderData-1.4.1.bundle').is_dir(), 'kept in the work folder')

    def test_a_seed_of_another_chain_stops_the_packaging(self):
        package, work, app, game, _ = self.make_work(chain='another-chain')
        with self.assertRaises(SystemExit) as stopped:
            package.place_shader_data(app, game)
        self.assertIn('another-chain', str(stopped.exception))
        self.assertFalse((app / 'Contents/Helpers').exists())

    def test_nothing_to_carry(self):
        package, work, app, game, _ = self.make_work(seed=False, libs=0)
        self.assertFalse(package.place_shader_data(app, game))
        self.assertFalse((app / 'Contents/Helpers').exists())
        self.assertFalse((game / 'build/shader-seed').exists())

    def test_assemble_takes_it(self):
        text = (ROOT / 'games/odyssey/scripts/package_native_app.py').read_text()
        body = text[text.index('\ndef assemble('):text.index('\ndef main(')]
        self.assertIn('if place_shader_data(app, game):', body)
        self.assertNotIn('bundle.clone_tree(seed', body, 'the seed is no longer loose in the app')
        self.assertNotIn('clone(lib, game / "build/shader-libs"', body, 'nor the libraries')
        self.assertIn('os.symlink("../Resources/game/build/shader-libs", macos / "shader-libs")', body,
                      'the runtime also looks beside the executable path (nvn_mtl.m exe_rel)')


class MarioKartSeedTool(unittest.TestCase):
    def test_the_seed_tool_records_after_its_last_write(self):
        # finish() writes every variant index again: recorded after it, packaging reads none of the 90,997 files
        main = (ROOT / 'games/mk8dx/scripts/prepare_mk8dx_shader_seed.py').read_text()
        main = main[main.index('def main():'):]
        last_finish = [m.end() for m in re.finditer(re.escape('tool.finish(output, seed.CHAIN)'), main)][-1]
        self.assertGreater(main.index("seed.record_verified(output, manifest['files'])"), last_finish)


if __name__ == '__main__':
    unittest.main()
