"""Animal Crossing: New Horizons's app packed as Tears of the Kingdom's is (2026-12-10; user 2026-12-09: "统一 以后 不要问我
必须和 塞尔达 统一！！！"): games/acnh/scripts/package_native_app.py puts the update's RomFS image in a GameData bundle and the
shader seed and libraries in a ShaderData bundle of their own (tools/port_app/game_data.py, shader_data.py), signs the app
without --deep, checks the runtime its launcher starts without running a program inside the new app, and reads each input
it checks against its pin once while it stays the same file (tools/port_app/digests.py; build_host.py keeps the image's
digest in the same record).

Before, the 10.4 GB image and the 22,357 seed files went loose into the app, signed --deep: an express update read the
image four times (build_host.py, verify_inputs, the signature, the seal check: 28 s) and every seed file once more, and
the new app's launcher ran its --check inside the freshly assembled app."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.port_app import bundle, digests as digests_module, game_data, pipelines, shader_data  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

DATA = b'romfs image bytes ' * 64
VERSION = '3.0.3'
FAKE_BUNDLE = ('clone_file', 'clone_tree', 'compile_launcher', 'icon', 'bundle_info', 'deployment_target', 'source_commit',
               'write_info', 'sign', 'verify_signature')


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def touch_later(path):
    s = os.stat(path)
    os.utime(path, ns=(s.st_atime_ns, s.st_mtime_ns + 5_000_000_000))


class Temp(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name).resolve()
        for module in (game_data, shader_data):
            quiet = mock.patch.object(module, 'say')
            quiet.start()
            self.addCleanup(quiet.stop)
        self.package = load('acnh_package_bundles', 'games/acnh/scripts/package_native_app.py')
        self.sha = hashlib.sha256(DATA).hexdigest()

    def fixture(self, *, seed_chain=None, seed_romfs=None):
        """A host work folder and a prepared folder verify_inputs passes, with a profile of their own (the real one pins
        the 10.4 GB image), and a seed when seed_chain is given."""
        prepared, work, fonts = self.root / 'prepared', self.root / 'native', self.root / 'fonts'
        romfs = prepared / 'update/romfs'
        romfs.mkdir(parents=True)
        (romfs / 'romfs.bin').write_bytes(DATA)
        (romfs / 'runtime-index.bin').write_bytes(b'index')
        (romfs / 'index.json').write_text(json.dumps({'status': 'pass', 'romfs_sha256': self.sha, 'romfs_size': len(DATA)}))
        modules = {name: f'{name} module'.encode() for name in ('main', 'subsdk0', 'sdk')}
        rewritten = {name: hashlib.sha256(data).hexdigest() for name, data in modules.items()}
        (work / 'rewritten').mkdir(parents=True)
        for name, data in modules.items():
            (work / f'rewritten/{name}.patched.bin').write_bytes(data)
        (work / 'host-info.json').write_text(json.dumps({'display_version': VERSION, 'prepared': str(prepared)}))
        runtime = work / 'build/acnh-native'
        runtime.parent.mkdir(parents=True)
        runtime.write_bytes(f'MNG_ACNH_VERSION:{VERSION}\0MNG_ACNH_DLC:none\0'.encode() + ''.join(rewritten.values()).encode())
        runtime.chmod(0o755)
        fonts.mkdir()
        rows = []
        for i in range(6):
            data = b'\0' * 8 + bytes([i + 1]) * 16
            (fonts / f'{i}-font.bfttf').write_bytes(data)
            rows.append(f'{{"{fonts}/{i}-font.bfttf",{len(data)}ULL,{len(data) - 8}ULL,"{hashlib.sha256(data).hexdigest()}"}}')
        (work / 'build/shared_fonts_config.h').write_text('#define SHARED_FONT_COUNT 6\n#define SHARED_FONT_ROWS '
                                                          + ','.join(rows) + '\n')
        if seed_chain is not None:
            seed = work / 'build/shader-seed'
            seed.mkdir()
            files = {f'{"a" * 64}-{"b" * 12}_b.metal': b'// shader', f'{"a" * 64}.variants': b'[]'}
            for name, data in files.items():
                (seed / name).write_bytes(data)
            (seed / 'seed-manifest.json').write_text(json.dumps({
                'chain': seed_chain, 'source_romfs_sha256': seed_romfs or self.sha, 'shaders': 1,
                'files': {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}}))
        expected = {'display_version': VERSION, 'cnmt_version_raw': 2228224, 'romfs_size': len(DATA),
                    'romfs_sha256': self.sha, 'rewritten_sha256': rewritten, 'exefs_sha256': {'main': '0' * 64}}
        return prepared, work, fonts, expected

    def verify(self, prepared, work, fonts, expected, reads=None):
        """verify_inputs as package() runs it: with the record in the host work folder, saved once every check passed.
        reads: the names of the files read (not taken from the record) are appended to it."""
        real = digests_module.file_sha256

        def counted(path):
            if reads is not None:
                reads.append(Path(path).name)
            return real(path)
        with mock.patch.object(self.package, 'prepared_profile', return_value=expected), \
                mock.patch.object(self.package, 'pinned_translator', return_value={'size': 1, 'sha256': '1' * 64}), \
                mock.patch.object(digests_module, 'file_sha256', side_effect=counted), \
                mock.patch.object(shader_data, 'file_sha256', side_effect=counted), mock.patch('builtins.print'):
            record = self.package.Digests(work / self.package.VERIFIED)
            result = self.package.verify_inputs(work, prepared, fonts, record)
            record.save()
        return result


class GameData(Temp):
    def test_the_image_goes_to_its_bundle_and_nothing_runs_in_the_new_app(self):
        prepared, work, fonts, expected = self.fixture()
        stage, data = self.root / 'ACNH.app.partial', work / 'build/data-bundles/GameData-3.0.3.bundle'
        verified = {'romfs/romfs.bin': {'size': len(DATA), 'sha256': self.sha}}

        def cloned_file(source, target):   # what the launcher's runtime link names must be there to be checked
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b'#!')
            target.chmod(0o755)
        with mock.patch.multiple(bundle, **{name: mock.DEFAULT for name in FAKE_BUNDLE}) as fake, \
                mock.patch.object(self.package, 'clone', side_effect=cloned_file) as cloned, \
                mock.patch.object(self.package, 'place_shader_data', return_value=False), \
                mock.patch.object(game_data, 'data_bundle', return_value=data) as made, \
                mock.patch.object(game_data, 'place') as placed:
            fake['source_commit'].return_value = None
            fake['bundle_info'].return_value = {}
            self.package.assemble(stage, work, prepared, fonts, None, None, expected, verified, {}, work / 'logs')
        targets = [str(c.args[1]) for c in cloned.call_args_list]
        self.assertFalse([t for t in targets if t.endswith('romfs/romfs.bin')], 'the image is in the GameData bundle')
        self.assertIn(str(stage / 'Contents/Resources/game/romfs/runtime-index.bin'), targets)
        made.assert_called_once_with(prepared / 'update/romfs/romfs.bin', self.sha, work / 'build/data-bundles', VERSION,
                                     self.package.BUNDLE_ID, work / 'logs')
        placed.assert_called_once_with(data, stage, stage / 'Contents/Resources/game/romfs/romfs.bin')
        fake['sign'].assert_called_once_with(stage, self.package.BUNDLE_ID, deep=False)
        # the new app's launcher is asked in the app's place (bundle.install_app), not while the app is put together
        self.assertNotRegex((ROOT / 'games/acnh/scripts/package_native_app.py').read_text(), r'''["']--check["']''')

    def test_a_runtime_the_launcher_cannot_start_stops_the_packaging(self):
        prepared, work, fonts, expected = self.fixture()
        verified = {'romfs/romfs.bin': {'size': len(DATA), 'sha256': self.sha}}
        with mock.patch.multiple(bundle, **{name: mock.DEFAULT for name in FAKE_BUNDLE}) as fake, \
                mock.patch.object(self.package, 'clone'), mock.patch.object(game_data, 'data_bundle'), \
                mock.patch.object(game_data, 'place'), mock.patch.object(self.package, 'place_shader_data', return_value=False):
            fake['source_commit'].return_value = None
            fake['bundle_info'].return_value = {}
            with self.assertRaisesRegex(ValueError, 'acnh-native'):
                self.package.assemble(self.root / 'ACNH.app.partial', work, prepared, fonts, None, None, expected,
                                      verified, {}, work / 'logs')


class Pipelines(Temp):
    """The warm-up lists and the Mac's pipeline archive, as Tears of the Kingdom's app carries them (2026-12-10; user
    2026-12-09: "统一 … 必须和 塞尔达 统一"): the game's shader list resolved against the seed into build/pso_title.tsv and
    build/pso_manifest.tsv, the archive made from them by the work folder's runtime (tools/port_app/pipelines.py), and
    links in Contents/MacOS, beside the path the launcher starts the runtime by: warm_start reads the lists beside
    shader-map.tsv there, par_load_prebuilt the archive at exe_rel("pipelines")."""

    def assemble(self, archive):
        prepared, work, fonts, expected = self.fixture(seed_chain=self.package.runtime_chain())
        stage = self.root / 'ACNH.app.partial'
        build = stage / 'Contents/Resources/game/build'
        verified = {'romfs/romfs.bin': {'size': len(DATA), 'sha256': self.sha},
                    'shader_seed': {'shaders': 1, 'files': 2}}

        def cloned_file(source, target):
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b'#!')
            target.chmod(0o755)

        def lists(game_list, seed, folder, logs):
            folder.mkdir(parents=True, exist_ok=True)
            made = [folder / 'pso_title.tsv', folder / 'pso_manifest.tsv']
            for path in made:
                path.write_text('R\tkey\tm\n')
            return made
        helper = work / 'build/pipeline-bundles/Pipelines.bundle'
        with mock.patch.multiple(bundle, **{name: mock.DEFAULT for name in FAKE_BUNDLE}) as fake, \
                mock.patch.object(self.package, 'clone', side_effect=cloned_file), \
                mock.patch.object(self.package, 'place_shader_data', return_value=False), \
                mock.patch.object(game_data, 'data_bundle'), mock.patch.object(game_data, 'place'), \
                mock.patch.object(pipelines, 'warm_lists', side_effect=lists) as warmed, \
                mock.patch.object(pipelines, 'mac_archive', return_value=helper if archive else None) as made, \
                mock.patch.object(pipelines, 'place') as placed:
            fake['source_commit'].return_value = None
            fake['bundle_info'].return_value = {}
            self.package.assemble(stage, work, prepared, fonts, None, None, expected, verified, {}, work / 'logs')
        return stage, build, work, helper, warmed, made, placed

    def test_the_lists_and_the_archive_are_made_and_reached_from_contents_macos(self):
        stage, build, work, helper, warmed, made, placed = self.assemble(archive=True)
        seed = work / 'build/shader-seed'
        warmed.assert_called_once_with(ROOT / 'games/acnh/assets/shader_list.tsv', seed, build, work / 'logs')
        made.assert_called_once_with(work / 'build/acnh-native', 'rewritten', build, seed, work, self.package.BUNDLE_ID,
                                     work / 'logs', cwd=work)
        placed.assert_called_once_with(helper, stage, build)
        for name in ('pso_title.tsv', 'pso_manifest.tsv', 'pipelines'):
            link = stage / 'Contents/MacOS' / name
            self.assertTrue(link.is_symlink(), name)
            self.assertEqual(os.readlink(link), f'../Resources/game/build/{name}', 'relative: the app moves')

    def test_without_an_archive_there_is_no_pipelines_link(self):
        stage, *_, placed = self.assemble(archive=False)
        placed.assert_not_called()
        self.assertFalse(os.path.lexists(stage / 'Contents/MacOS/pipelines'))
        self.assertTrue((stage / 'Contents/MacOS/pso_manifest.tsv').is_symlink())

    def test_the_game_has_a_shader_list_for_the_seed_to_resolve(self):
        text = game_text((ROOT / 'games/acnh/assets/shader_list.tsv'))
        self.assertTrue(text.startswith('# Animal Crossing: New Horizons shader list'))
        self.assertGreater(sum(1 for line in text.splitlines() if line.startswith('R\t')), 400)

    def test_the_title_comes_after_the_whole_warm_up(self):
        text = game_text((ROOT / 'games/acnh/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'))
        start = text.index('\nstatic void warm_start(void) {')
        body = text[start:text.index('\n}\n', start)]
        title = body.index('while (!atomic_load(&g_warm_priority_done)) usleep(2000);')
        tail = body[title:]
        self.assertIn('getenv("TOTK_WARM_BEFORE_TITLE")', tail, "Tears of the Kingdom's switch, =0 the title list only")
        self.assertIn('while (atomic_load(&g_warm_running)) usleep(5000);', tail, 'the whole warm-up before the title')
        self.assertIn('预热和管线存档完成后才进标题', tail, "the log line Tears of the Kingdom's start writes")


class ShaderLibraries(unittest.TestCase):
    """The seed's shaders are compiled into the app ahead of play, as Tears of the Kingdom's are (build_app.step_shader_libs,
    the same step, not a copy): the app carried none and the game compiled 801 shaders from source at the start
    (2026-12-12). They are made after the seed and before the packaging, which puts build/shader-libs in the ShaderData
    bundle (place_shader_data)."""

    def test_the_seed_is_compiled_after_it_is_made_and_before_the_app(self):
        build = load('acnh_build_libs', 'games/acnh/build.py')
        import build_app
        order = []
        with tempfile.TemporaryDirectory() as tmp:
            work, native = Path(tmp) / 'work', Path(tmp) / 'work/native'
            with mock.patch.object(build, 'run', side_effect=lambda cmd, work, name, *a, **k: order.append(name)), \
                    mock.patch.object(build_app, 'step_shader_libs',
                                      side_effect=lambda *a, **k: order.append(('libs', a, k))):
                build.finish_app(work, 'python', work / 'prepared', native, work / 'fonts', None, None, work / 'A.app')
        self.assertEqual([o if isinstance(o, str) else o[0] for o in order], ['shader-seed', 'libs', 'package'])
        _, args, kwargs = order[1]
        self.assertEqual(args, (native, work / 'logs'))
        self.assertEqual(kwargs, {'version': 'acnh', 'seed': native / 'build/shader-seed', 'patched_variants': False,
                                  'stage': '6/7 shaders'})


class Digests(Temp):
    def test_the_inputs_are_read_once_while_they_stay_the_same_files(self):
        prepared, work, fonts, expected = self.fixture()
        first, second = [], []
        _, verified, _ = self.verify(prepared, work, fonts, expected, first)
        self.verify(prepared, work, fonts, expected, second)
        self.assertEqual(verified['romfs/romfs.bin'], {'size': len(DATA), 'sha256': self.sha})
        self.assertIn('romfs.bin', first)
        self.assertIn('main.patched.bin', first)
        self.assertIn('0-font.bfttf', first)
        self.assertEqual(second, [], 'the second packaging reads none of them again')

    def test_a_changed_image_is_read_again_and_must_be_the_pinned_one(self):
        prepared, work, fonts, expected = self.fixture()
        self.verify(prepared, work, fonts, expected)
        image = prepared / 'update/romfs/romfs.bin'
        touch_later(image)
        reads = []
        self.verify(prepared, work, fonts, expected, reads)
        self.assertEqual(reads, ['romfs.bin'])
        image.write_bytes(DATA[:-1] + b'!')   # the same size, other bytes
        with self.assertRaisesRegex(ValueError, 'SHA-256 mismatch for romfs.bin'):
            self.verify(prepared, work, fonts, expected)

    def test_a_failed_compilation_says_the_compiler_s_words(self):
        """Report 2377 (2027-01-01): "Host compilation failed; see …/build.log", and nobody sent that log."""
        host = load('acnh_build_host_words', 'games/acnh/build_host.py')
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / 'build.log'
            log.write_text('x.m:3:1: error: no type named Y\n' + 'clang -c a.c\n' * 400 + 'make: *** [a.o] Error 1\n')
            said = host.compiler_said(log)
        self.assertIn('error: no type named Y', said)
        self.assertIn('make: *** [a.o] Error 1', said)
        self.assertLess(len(said.splitlines()), 30)

    def test_build_host_keeps_the_image_s_digest_in_the_same_record(self):
        prepared, work, fonts, expected = self.fixture()
        host = load('acnh_build_host_bundles', 'games/acnh/build_host.py')
        self.assertEqual(host.VERIFIED, self.package.VERIFIED)
        image = prepared / 'update/romfs/romfs.bin'
        record = host.Digests(work / host.VERIFIED)
        host.check_image(image, self.sha, record)
        record.save()
        reads = []
        self.verify(prepared, work, fonts, expected, reads)
        self.assertNotIn('romfs.bin', reads, 'the packaging takes the digest build_host.py recorded')
        with self.assertRaisesRegex(ValueError, 'SHA-256 mismatch'):
            host.check_image(image, '0' * 64, host.Digests(work / host.VERIFIED))
        link = self.root / 'link.bin'
        link.symlink_to(image)
        with self.assertRaisesRegex(ValueError, 'missing regular input'):
            host.check_image(link, self.sha, host.Digests(work / host.VERIFIED))


class ShaderData(Temp):
    def test_the_seed_is_checked_by_its_recorded_digests_and_against_the_romfs(self):
        prepared, work, fonts, expected = self.fixture(seed_chain=self.package.runtime_chain())
        first, second = [], []
        _, verified, _ = self.verify(prepared, work, fonts, expected, first)
        self.verify(prepared, work, fonts, expected, second)
        self.assertEqual(verified['shader_seed']['files'], 2)
        self.assertIn(f'{"a" * 64}.variants', first)
        self.assertEqual(second, [], 'the seed files are not read again')
        (work / 'build/shader-seed' / f'{"a" * 64}.variants').write_bytes(b'[1]')
        with self.assertRaisesRegex(ValueError, 'does not check out'):
            self.verify(prepared, work, fonts, expected)

    def test_a_seed_of_another_chain_or_romfs_is_refused(self):
        for chain, romfs, said in ((None, 'c' * 64, 'prepared for other inputs'), ('another-chain', None, 'another-chain')):
            with self.subTest(chain=chain):
                with tempfile.TemporaryDirectory() as tmp, mock.patch.object(self, 'root', Path(tmp).resolve()):
                    prepared, work, fonts, expected = self.fixture(seed_chain=chain or self.package.runtime_chain(),
                                                                   seed_romfs=romfs)
                    with self.assertRaisesRegex(ValueError, said):
                        self.verify(prepared, work, fonts, expected)

    def make_libs(self, work, *names):
        libs = work / 'build/shader-libs'
        libs.mkdir(parents=True)
        for name in names:
            (libs / name).write_bytes(b'MTLB' + name.encode())
        return libs

    def test_the_seed_and_libraries_go_to_a_signed_shader_data_bundle(self):
        prepared, work, fonts, expected = self.fixture(seed_chain=self.package.runtime_chain())
        libs = self.make_libs(work, f'{1:064x}.metallib', f'{2:064x}.metallib')
        (libs / f'{3:064x}.metallib').write_bytes(b'\0' * 4)   # not a Metal library: left out, as before
        (libs / 'compiler.txt').write_text('metal 1\n')        # read by nothing the app runs
        app = self.root / 'Animal Crossing New Horizons.app.partial'
        game = app / 'Contents/Resources/game'
        game.mkdir(parents=True)
        self.assertTrue(self.package.place_shader_data(app, game, work, VERSION, work / 'build/shader-seed', self.root / 'logs'))
        helper = app / 'Contents/Helpers/ShaderData-3.0.3.bundle'
        verified = subprocess.run(['codesign', '--verify', '--strict', str(helper)], capture_output=True, text=True)
        self.assertEqual(verified.returncode, 0, verified.stderr)
        info = plistlib.loads((helper / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleIdentifier'], 'org.macnativegames.acnh.shaders.3.0.3')
        for name in ('shader-seed', 'shader-libs'):
            link = game / 'build' / name
            self.assertTrue(link.is_symlink())
            self.assertFalse(os.readlink(link).startswith('/'), 'relative: the app moves')
            self.assertEqual(link.resolve(), (helper / 'Contents/Resources' / name).resolve())
        self.assertEqual(sorted(p.name for p in (game / 'build/shader-libs').iterdir()),
                         [f'{1:064x}.metallib', f'{2:064x}.metallib'])
        self.assertTrue((game / 'build/shader-seed/seed-manifest.json').is_file())
        self.assertTrue((work / 'build/shader-bundles/ShaderData-3.0.3.bundle').is_dir(), 'kept in the work folder')

    def test_nothing_to_carry(self):
        work = self.root / 'native'
        app = self.root / 'A.app.partial'
        game = app / 'Contents/Resources/game'
        game.mkdir(parents=True)
        self.assertFalse(self.package.place_shader_data(app, game, work, VERSION, None, self.root / 'logs'))
        self.assertFalse((app / 'Contents/Helpers').exists())
        self.assertFalse((game / 'build/shader-seed').exists())

    def test_the_runtime_reads_them_through_the_links_it_always_read(self):
        text = game_text((ROOT / 'games/acnh/scripts/package_native_app.py'))
        body = text[text.index('\ndef assemble('):text.index('\ndef main(')]
        self.assertNotIn('bundle.clone_tree(seed', body, 'the seed is no longer loose in the app')
        self.assertIn('os.symlink("../Resources/game/build/shader-libs", macos / "shader-libs")', body,
                      'the runtime looks for the libraries beside its executable path')
        self.assertIn('os.symlink("../Resources/game/build/shader-seed", macos / "shader-seed")', body,
                      'and reads the warm-up list from Contents/MacOS/shader-seed (nvn_mtl.m warm_start)')


class PinnedTranslator(unittest.TestCase):
    """games/acnh/prebuilt/macos-arm64/totk_xlate is a link to games/mvdk's byte-identical translator (unification): the host
    build follows it inside the repository only, to a regular file of the pinned SHA-256 (2026-12-12: an express update
    stopped with "missing regular input" on the link)."""

    def test_the_repository_link_names_the_pinned_regular_file(self):
        host = load('acnh_build_host_translator', 'games/acnh/build_host.py')
        real = host.pinned_translator()
        self.assertTrue(real.is_file() and not real.is_symlink())
        self.assertTrue(real.is_relative_to(ROOT.resolve()))
        pin = (ROOT / 'games/acnh/prebuilt/macos-arm64/totk_xlate.sha256').read_text().split()[0]
        self.assertEqual(hashlib.sha256(real.read_bytes()).hexdigest(), pin)

    def test_a_link_out_of_the_repository_or_another_file_is_refused(self):
        host = load('acnh_build_host_translator2', 'games/acnh/build_host.py')
        with tempfile.TemporaryDirectory() as t:
            t = Path(t).resolve(); root = t / 'repo'; here = root / 'games/acnh'
            folder = here / 'prebuilt/macos-arm64'; folder.mkdir(parents=True)
            body = b'translator bytes'
            (folder / 'totk_xlate.sha256').write_text(hashlib.sha256(body).hexdigest() + '  totk_xlate\n')
            (t / 'outside').write_bytes(body)
            (folder / 'totk_xlate').symlink_to(t / 'outside')
            with self.assertRaisesRegex(ValueError, 'outside the repository'):
                host.pinned_translator(here, root)
            (folder / 'totk_xlate').unlink()
            other = root / 'games/mvdk/prebuilt/macos-arm64'; other.mkdir(parents=True)
            (other / 'totk_xlate').write_bytes(b'another translator')
            (folder / 'totk_xlate').symlink_to('../../../mvdk/prebuilt/macos-arm64/totk_xlate')
            with self.assertRaisesRegex(ValueError, 'SHA-256 mismatch'):
                host.pinned_translator(here, root)
            (other / 'totk_xlate').write_bytes(body)
            self.assertEqual(host.pinned_translator(here, root), (other / 'totk_xlate').resolve())


if __name__ == '__main__':
    unittest.main()
