"""tools/port_app/pipelines.py: a port's app carries the warm-up lists and the Mac pipeline archive made from them while
packaging, as Tears of the Kingdom's build_app.py makes its own (user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！").
Mario Kart 8 Deluxe's first start on a new data folder warmed 0 render pipelines (its app carried no list of them) and its
first race compiled 2,000 on the spot ("建管线 2000 次，从存档取 0 次，现编 2000 次")."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.port_app import bundle, game_data, pipelines, shader_data  # noqa: E402

FILL = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/totk_pipeline_archive_port_fill.h'
ARCHIVE = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn/totk_pipeline_archive.h'
DEFAULT = hashlib.sha256(b'{"attr":{},"fout":{},"img":{},"tex":{}}').hexdigest()[:12]   # shader_list.DEFAULT_SUFFIX
ARCH = 'applegpu_test'


def key_of(vs, fs):
    """A render pipeline key (nvn_pso_skey.h pso_skey, 544 bytes) naming two variants, as hex."""
    name = lambda v: v.encode().ljust(80, b'\0')
    return (name(vs) + name(fs) + bytes(544 - 160)).hex()


def variant(key):
    return f'{key}-{DEFAULT}'


class Temp(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)


class TheRuntimeMakesTheMacArchive(unittest.TestCase):
    def test_the_ports_tool_makes_the_mac_app_s_archive_when_asked(self):
        """The ports' pipeline-archive mode made only the device's archive (its libraries and one pipeline a file) until
        2026-12-09; with TOTK_PIPELINE_ARCHIVE_HOST=1 it makes the Mac app's, as Tears of the Kingdom's tool does."""
        body = FILL.read_text().split('int mtl_pipeline_archive_tool(', 1)[1]
        self.assertIn('getenv("TOTK_PIPELINE_ARCHIVE_HOST")', body)
        self.assertRegex(body, r'if \(!\(host && !strcmp\(host, "1"\)\)\) \{ setenv\("TOTK_SHADER_DEVICE_LIBS", "1", 1\); '
                               r'setenv\("TOTK_PIPELINE_ARCHIVE_BATCH", "1", 1\); \}')
        self.assertEqual(len(re.findall(r'setenv\("TOTK_SHADER_DEVICE_LIBS"', body)), 1)

    def test_the_schema_is_the_runtime_s_and_build_app_s(self):
        import build_app
        schema = int(re.search(r'#define PAR_SCHEMA (\d+)', ARCHIVE.read_text()).group(1))
        self.assertEqual(pipelines.PAR_SCHEMA, schema)
        self.assertEqual(build_app.PAR_SCHEMA, schema)


class PipelineFiles(Temp):
    """The files the app carries are the ones build_app.mac_pipeline_files makes of the same tool output."""
    def made(self):
        made = self.root / 'cache/pipelines'
        made.mkdir(parents=True)
        for i, (name, keys) in enumerate((('a', 'k1\nk2\n'), ('b', 'k2\nk3\nk3\n'), ('c', 'k1\n'), ('d', 'k4\n'))):
            (made / f'{name}.metalarchive').write_bytes(name.encode() * 100)
            (made / f'{name}.keys').write_text(keys)
            for p in (made / f'{name}.metalarchive', made / f'{name}.keys'):
                os.utime(p, (1_700_000_000 + i * 10, 1_700_000_000 + i * 10))
        (made / 'float-rmw-lowered.txt').write_text(f'{ARCH}\tc9\nother\tc8\n')
        return made

    def test_the_same_files_as_build_app(self):
        import build_app
        made = self.made()
        zelda, ours = self.root / 'zelda', self.root / 'ours'
        self.assertEqual(pipelines.pipeline_files(made, ours, ARCH, 'chain-x'),
                         build_app.mac_pipeline_files(made, zelda, ARCH, 'chain-x'))
        names = sorted(p.name for p in zelda.iterdir())
        self.assertEqual(sorted(p.name for p in ours.iterdir()), names)
        for name in names:
            self.assertEqual((ours / name).read_bytes(), (zelda / name).read_bytes(), name)
        # each key once, in the newest file listing it: a (k1, k2) is superseded by c and b and not carried
        self.assertEqual((ours / f'pipelines-{ARCH}.tsv').read_text(), 'k2\tb\nk3\tb\nk1\tc\nk4\td\n')
        self.assertNotIn(f'pipelines-{ARCH}-a.metalarchive', names)
        self.assertEqual(json.loads((ours / f'pipelines-{ARCH}.json').read_text()),
                         {'schema': pipelines.PAR_SCHEMA, 'chain': 'chain-x', 'arch': ARCH, 'pipelines': 4})
        # the stamp that tells an unchanged archive is build_app's, and the archive files keep the tool's times
        self.assertEqual(pipelines.files_stamp(ours), build_app.pipeline_files_stamp(zelda))

    def test_no_pipelines_no_files(self):
        (self.root / 'cache/pipelines').mkdir(parents=True)
        self.assertEqual(pipelines.pipeline_files(self.root / 'cache/pipelines', self.root / 'out', ARCH, 'c'), 0)
        self.assertEqual(list((self.root / 'out').iterdir()), [])


class WarmLists(Temp):
    """build/pso_title.tsv and build/pso_manifest.tsv from the game's list for the app's seed (shader_list.py resolve, as
    build_app.resolve_lists), with a port's seed, which has no shader-keys.json."""
    def seed(self, keys):
        seed = self.root / 'seed'
        seed.mkdir()
        (seed / 'seed-manifest.json').write_text(json.dumps({'chain': 'chain-x', 'files': {}}))
        for key in keys:
            (seed / f'{key}.variants').write_text(json.dumps([{'variant': variant(key), 'deps': {}}]))
        return seed

    def test_the_rows_the_seed_serves(self):
        vs, fs, lost = 'a' * 64, 'b' * 64, 'c' * 64
        seed = self.seed([vs, fs])
        listed = self.root / 'game/assets/shader_list.tsv'
        listed.parent.mkdir(parents=True)
        served, other = key_of(variant(vs) + '_b', variant(fs) + '_b'), key_of(variant(vs) + '_b', variant(lost) + '_b')
        listed.write_text(f'# a list\nR\t{served}\tm\nR\t{other}\tm\n')
        build = self.root / 'app/build'
        made = pipelines.warm_lists(listed, seed, build, self.root / 'logs')
        self.assertEqual(made, [build / 'pso_title.tsv', build / 'pso_manifest.tsv'])
        rows = [line for line in (build / 'pso_manifest.tsv').read_text().splitlines() if not line.startswith('#')]
        self.assertEqual(rows, [f'R\t{served}'])   # the row naming a shader of no seed is left out
        self.assertEqual(pipelines.rows(build / 'pso_title.tsv'), 0)

    def test_without_a_list_or_a_seed_the_app_has_none(self):
        build = self.root / 'app/build'
        build.mkdir(parents=True)
        for name in ('pso_title.tsv', 'pso_manifest.tsv'):
            (build / name).write_text('R\told\n')   # an earlier packaging's
        self.assertEqual(pipelines.warm_lists(self.root / 'none.tsv', self.seed([]), build, self.root / 'logs'), [])
        self.assertEqual(pipelines.warm_lists(self.root / 'none.tsv', None, build, self.root / 'logs'), [])
        self.assertEqual(sorted(build.iterdir()), [])


FAKE_TOOL = r'''#!{python}
import json, os, sys
from pathlib import Path
Path(os.environ['RECORD']).write_text(json.dumps(dict(argv=sys.argv[1:], cwd=os.getcwd(), env={{k: v for k, v in os.environ.items() if k.startswith('TOTK_')}})))
made = Path(os.environ['TOTK_SHADER_CACHE']) / 'pipelines'
made.mkdir(parents=True, exist_ok=True)
if os.environ['TOTK_PAR_RECHECK'] == '1' or not (made / 'p1.metalarchive').exists():
    (made / 'p1.metalarchive').write_bytes(b'archive')
    (made / 'p1.keys').write_text('k1\nk2\n')
print('管线存档：填充完成')
print(json.dumps(dict(render=2, compute=0, kept=0, missing=1, failed=0, seconds=0.1, write_failed=0, arch='{arch}')))
'''


@unittest.skipUnless(shutil.which('codesign'), 'needs codesign')
class MacArchive(Temp):
    """The tool run as build_app.mac_pipelines runs it, and its files as a signed Pipelines bundle placed in the app."""
    def setUp(self):
        super().setUp()
        self.work = self.root / 'work'
        self.program = self.work / 'build/game-native'
        (self.work / 'build/shader-libs').mkdir(parents=True)
        (self.work / 'build/shader-libs/0f.metallib').write_bytes(b'lib')
        self.program.write_text(FAKE_TOOL.format(python=sys.executable, arch=ARCH))
        self.program.chmod(0o755)
        self.seed = self.work / 'build/shader-seed'
        self.seed.mkdir()
        (self.seed / 'seed-manifest.json').write_text(json.dumps({'chain': 'chain-x'}))
        (self.seed / 'pso_manifest.tsv').write_text('C\tcompute\n')
        self.app = self.root / 'G.app.partial'
        self.build = self.app / 'Contents/Resources/game/build'
        self.build.mkdir(parents=True)
        (self.build / 'pso_title.tsv').write_text('# title\n')
        (self.build / 'pso_manifest.tsv').write_text('R\tkey\n')
        self.record = self.root / 'record.json'
        patcher = mock.patch.dict(os.environ, RECORD=str(self.record))
        patcher.start()
        self.addCleanup(patcher.stop)

    def archive(self):
        return pipelines.mac_archive(self.program, 'rewritten/local', self.build, self.seed, self.work, 'org.example.g',
                                     self.root / 'logs', cwd=self.work)

    def test_the_tool_runs_as_build_app_runs_it_and_its_bundle_is_signed(self):
        helper = self.archive()
        run = json.loads(self.record.read_text())
        self.assertEqual(run['argv'], ['rewritten/local', 'pipeline-archive', str(self.build / 'pso_title.tsv'),
                                       str(self.build / 'pso_manifest.tsv'), str(self.seed / 'pso_manifest.tsv')])
        self.assertEqual(Path(run['cwd']).resolve(), self.work.resolve())
        folder = self.work / 'build/mac-pipelines'
        self.assertEqual({k: run['env'][k] for k in ('TOTK_SHADER_CACHE', 'TOTK_SHADER_SEED_DIR', 'TOTK_PIPELINE_ARCHIVE_HOST',
                                                      'TOTK_DEBUG_LOG', 'TOTK_PAR_RECHECK')},
                         {'TOTK_SHADER_CACHE': str(folder / 'cache'), 'TOTK_SHADER_SEED_DIR': str(self.seed),
                          'TOTK_PIPELINE_ARCHIVE_HOST': '1', 'TOTK_DEBUG_LOG': '1', 'TOTK_PAR_RECHECK': '1'})
        self.assertNotIn('TOTK_SHADER_DEVICE_LIBS', run['env'])
        self.assertEqual(helper, self.work / 'build/pipeline-bundles' / pipelines.BUNDLE)
        carried = helper / 'Contents/Resources/pipelines'
        self.assertEqual(sorted(p.name for p in carried.iterdir()),
                         [f'pipelines-{ARCH}-p1.metalarchive', f'pipelines-{ARCH}.json', f'pipelines-{ARCH}.tsv'])
        subprocess.run(['codesign', '--verify', '--strict', str(helper)], check=True, capture_output=True)
        signed = (helper / 'Contents/_CodeSignature/CodeResources').read_bytes()

        # the same inputs again: the pipelines are kept, not checked again, and the bundle is not signed again
        self.archive()
        self.assertEqual(json.loads(self.record.read_text())['env']['TOTK_PAR_RECHECK'], '0')
        self.assertEqual((helper / 'Contents/_CodeSignature/CodeResources').read_bytes(), signed)
        # a list changed: the last packaging's pipelines are checked against it (TOTK_PAR_RECHECK=1), not thrown away
        (self.build / 'pso_manifest.tsv').write_text('R\tkey\nR\tkey2\n')
        self.archive()
        self.assertEqual(json.loads(self.record.read_text())['env']['TOTK_PAR_RECHECK'], '1')

        target = pipelines.place(helper, self.app, self.build)
        self.assertEqual(target, self.app / 'Contents/Helpers' / pipelines.BUNDLE)
        link = self.build / 'pipelines'
        self.assertTrue(link.is_symlink())
        self.assertFalse(os.path.isabs(os.readlink(link)))
        self.assertEqual(link.resolve(), (target / 'Contents/Resources/pipelines').resolve())
        self.assertTrue((link / f'pipelines-{ARCH}.json').is_file())

    def test_pipelines_that_could_not_be_made_do_not_drop_the_others(self):
        """Report 2334: the tool exits 1 when a listed pipeline could not be made, and 30,614 good ones went with it."""
        self.program.write_text(FAKE_TOOL.format(python=sys.executable, arch=ARCH).replace(' failed=0', ' failed=3') + 'sys.exit(1)\n')
        helper = self.archive()
        self.assertTrue((helper / 'Contents/Resources/pipelines' / f'pipelines-{ARCH}-p1.metalarchive').is_file())
        self.assertIn('partial', (self.work / 'build/mac-pipelines/inputs.txt').read_text())   # tried again next time
        self.program.write_text(self.program.read_text().replace('render=2', 'render=0'))
        self.assertIsNone(self.archive())   # it made none: the first start does

    def test_no_lists_no_archive(self):
        for name in ('pso_title.tsv', 'pso_manifest.tsv'):
            (self.build / name).unlink()
        (self.seed / 'pso_manifest.tsv').unlink()
        self.assertIsNone(self.archive())
        self.assertFalse(self.record.exists())

    def test_a_failed_tool_leaves_the_first_start_to_fill_it(self):
        self.program.write_text('#!/bin/sh\necho broken\nexit 3\n')
        self.assertIsNone(self.archive())


class MarioKart(Temp):
    """games/mk8dx/scripts/package_app.py takes the shared steps: the shader data bundle placed (tools/port_app/shader_data.py),
    the lists into the app's build folder, the archive made from them by the work folder's runtime, its bundle placed, the
    app signed without --deep (the bundles keep their own signatures, as build_app.sign_app leaves Tears of the Kingdom's)."""
    def module(self):
        spec = importlib.util.spec_from_file_location('mk8dx_package_app_test', ROOT / 'games/mk8dx/scripts/package_app.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def test_the_app_carries_the_lists_and_the_archive_made_from_them(self):
        package = self.module()
        work, stage = self.root / 'work', self.root / 'M.app.partial'
        for folder in ('fonts', 'mii'):
            (self.root / folder).mkdir()
        files = {'runtime': work / 'build/mk8dx-native', 'translator': work / 'x', 'spirv-cross': work / 'y',
                 'modules': work / 'rewritten/local', 'romfs': work / 'romfs', 'fonts': self.root / 'fonts',
                 'mii-model': self.root / 'mii', 'aoc': [], 'seed': work / 'build/shader-seed', 'libs': []}
        game_build = stage / 'Contents/Resources/game/build'
        helper = work / 'build/pipeline-bundles/Pipelines.bundle'
        shaders = work / 'build/shader-bundles/ShaderData-4.0.1.bundle'
        data = work / 'build/data-bundles/GameData-4.0.1.bundle'
        calls = []
        with mock.patch.multiple(bundle, clone_file=mock.DEFAULT, clone_tree=mock.DEFAULT, compile_launcher=mock.DEFAULT,
                                 icon=mock.Mock(return_value=None), write_info=mock.DEFAULT, source_commit=mock.Mock(return_value=None),
                                 verify_signature=mock.DEFAULT, sign=mock.DEFAULT) as fake, \
                mock.patch.object(pipelines, 'warm_lists', side_effect=lambda *a, **k: calls.append(('lists', a, k))), \
                mock.patch.object(pipelines, 'mac_archive', side_effect=lambda *a, **k: calls.append(('archive', a, k)) or helper), \
                mock.patch.object(pipelines, 'place', side_effect=lambda *a, **k: calls.append(('place', a, k))), \
                mock.patch.object(shader_data, 'shader_bundle', side_effect=lambda *a, **k: calls.append(('shaders', a, k)) or shaders), \
                mock.patch.object(shader_data, 'place', side_effect=lambda *a, **k: calls.append(('place shaders', a, k))), \
                mock.patch.object(game_data, 'data_bundle', side_effect=lambda *a, **k: calls.append(('data', a, k)) or data), \
                mock.patch.object(game_data, 'place', side_effect=lambda *a, **k: calls.append(('place data', a, k))):
            package.assemble(stage, files, None, None, work)
        # the image in its GameData bundle (tools/port_app/game_data.py), its SHA-256 the pinned one verify() checked
        self.assertEqual(calls.pop(0), ('data', (files['romfs'] / 'romfs.bin', package.EXPECTED['romfs']['sha256'],
                                                 work / 'build/data-bundles', package.VERSION, package.BUNDLE_ID, work / 'logs'), {}))
        self.assertEqual(calls.pop(0), ('place data', (data, stage, stage / 'Contents/Resources/game/romfs/romfs.bin'), {}))
        self.assertEqual(calls.pop(0), ('shaders', (files['seed'], [], work / 'build/shader-bundles', package.VERSION,
                                                    package.BUNDLE_ID, work / 'logs'), {}))
        self.assertEqual(calls.pop(0), ('place shaders', (shaders, stage, game_build), {}))
        cloned = [str(c.args[1]) for c in fake['clone_tree'].call_args_list + fake['clone_file'].call_args_list]
        self.assertFalse([c for c in cloned if '/shader-seed' in c or '/shader-libs' in c], 'not loose in the app any more')
        self.assertFalse([c for c in cloned if c.endswith('/romfs.bin')], 'the image is in the GameData bundle')
        self.assertEqual(sorted(c.rsplit('/', 1)[1] for c in cloned if '/romfs/' in c), ['index.json', 'runtime-index.bin'])
        self.assertEqual([c[0] for c in calls], ['lists', 'archive', 'place'])
        self.assertEqual(calls[0][1], (package.SHADER_LIST, files['seed'], game_build, work / 'logs'))
        self.assertEqual(calls[1][1], (files['runtime'], 'rewritten/local', game_build, files['seed'], work, package.BUNDLE_ID,
                                       work / 'logs'))
        self.assertEqual(calls[1][2], {'cwd': work})
        self.assertEqual(calls[2][1], (helper, stage, game_build))
        fake['sign'].assert_called_once_with(stage, package.BUNDLE_ID, deep=False)
        self.assertEqual(package.SHADER_LIST, ROOT / 'games/mk8dx/assets/shader_list.tsv')

    def test_a_full_build_makes_the_seed_again_when_the_list_changed(self):
        spec = importlib.util.spec_from_file_location('mk8dx_build_test', ROOT / 'games/mk8dx/scripts/build_mk8dx.py')
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        seed = self.root / 'seed'
        seed.mkdir()
        listed = build.HERE / 'assets/shader_list.tsv'
        current = build.sha(listed) if listed.is_file() else None
        (seed / 'seed-manifest.json').write_text(json.dumps({'shader_list_sha256': current}))
        self.assertTrue(build.seed_list_current(seed))
        (seed / 'seed-manifest.json').write_text(json.dumps({'shader_list_sha256': None if current else 'f' * 64}))
        self.assertFalse(build.seed_list_current(seed))

    def test_an_express_update_makes_the_seed_again_when_the_list_changed(self):
        """Tears of the Kingdom's express update translates the new shaders of a grown list (update_runtime.py
        list_adds_shaders, user 2026-11-17: "极速更新也要补新着色器"). Mario Kart 8 Deluxe's (games/mk8dx/build.py update:
        build_mk8dx.py --runtime-only) never ran step 7: on 2026-12-09 its seed, made before the list, lacked the list's two
        integer colour output variants, so the warm-up lists named the float ones and both pipelines failed to build
        ("output of type float4 is not compatible with a MTLPixelFormatRGBA32Uint color attachment")."""
        spec = importlib.util.spec_from_file_location('mk8dx_build_express', ROOT / 'games/mk8dx/scripts/build_mk8dx.py')
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        args = build.argparse.Namespace(skip_seed=False, developer_dir=None, jobs=1)
        for ready, current, made in ((True, False, True), (True, True, False), (False, False, False)):
            with self.subTest(seed_ready=ready, list_current=current):
                calls = []
                with mock.patch.object(build, 'exefs_problem', return_value=''), \
                        mock.patch.object(build, 'rewritten_wrong', return_value=[]), \
                        mock.patch.object(build, 'seed_ready', return_value=ready), \
                        mock.patch.object(build, 'seed_list_current', return_value=current), \
                        mock.patch.object(build, 'step_runtime', side_effect=lambda *a: calls.append('runtime')), \
                        mock.patch.object(build, 'step_shaders', side_effect=lambda *a: calls.append('shaders')):
                    build.runtime_only(args, sys.executable, self.root)
                # after the runtime: the seed tool runs the translator step 6 built; no seed (--skip-seed) stays without one
                self.assertEqual(calls, ['runtime', 'shaders'] if made else ['runtime'])


class LauncherCounter(unittest.TestCase):
    """MNG Launcher shows the running step's last 'N/M' as its counter (tools/builder_jobs/build_job.py Steps.count). The
    ports' loader printed 'relocate <module> N/M' every 10,000 relocations, and the pipeline step runs that loader before
    its tool counts anything, so Mario Kart 8 Deluxe's archive step showed "30000/32751" for a minute (2026-12-09).
    Tears of the Kingdom's loader prints no such line; the loaders print only the total ("relocated <module> N entries")."""
    LEFT = set()   # only shrinks

    def test_no_runtime_prints_a_relocation_counter(self):
        printing = {p.relative_to(ROOT / 'games').parts[0] for p in ROOT.glob('games/*/runtime/*.c')
                    if 'relocate %s %u/%u' in p.read_text(errors='replace')}
        self.assertEqual(printing, self.LEFT, 'a loader that counts relocations shows that count as the pipeline step\'s')

    def test_the_counter_reads_the_tool_s_own_count(self):
        from tools.builder_jobs import build_job
        with tempfile.TemporaryDirectory() as folder:
            steps = build_job.Steps(Path(folder), 0)
            (Path(folder) / 'mac-pipelines.log').write_text(
                '[odyssey] relocated sdk 32751 entries\n[dm] [nvn-mtl] [pipeline-archive] 512 / 984 pipelines checked or built\n')
            self.assertEqual(steps.count('mac-pipelines'), (512, 984))


class Odyssey(Temp):
    """games/odyssey/scripts/package_native_app.py takes the same steps as Mario Kart 8 Deluxe's (user 2026-12-09: "统一 以后
    不要问我 必须和 塞尔达 统一！！！"): the lists resolved into the app's build folder (shader_list.py resolve, as
    build_app.resolve_lists, no longer export and rename), the archive made from them by the work folder's runtime, its
    bundle placed. Odyssey's runtime reads them beside the path it is started by, Contents/MacOS (nvn_mtl.m exe_rel), so
    they are linked there."""
    def load(self, work):
        os.environ['ODYSSEY_WORK'], os.environ['ODYSSEY_APP'] = str(work), str(self.root / 'Odyssey.app')
        self.addCleanup(os.environ.pop, 'ODYSSEY_WORK', None)
        self.addCleanup(os.environ.pop, 'ODYSSEY_APP', None)
        spec = importlib.util.spec_from_file_location('odyssey_package_pipelines', ROOT / 'games/odyssey/scripts/package_native_app.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def assemble(self, archive=True):
        work = self.root / 'work'
        (work / 'rewritten').mkdir(parents=True)
        (work / 'rewritten/main').write_text('module')
        (work / 'build/shader-seed').mkdir(parents=True)
        (work / 'build/shader-seed/seed-manifest.json').write_text('{}')
        package = self.load(work)
        app = self.root / 'Odyssey.app.partial'
        game_build = app / 'Contents/Resources/game/build'
        helper = work / 'build/pipeline-bundles/Pipelines.bundle'
        calls = []

        def lists(game_list, seed, build, logs, python=None):
            calls.append(('lists', (game_list, seed, build, logs), {}))
            build.mkdir(parents=True, exist_ok=True)
            for name in ('pso_title.tsv', 'pso_manifest.tsv'):
                (build / name).write_text('R\tkey\n')
            return [build / 'pso_title.tsv', build / 'pso_manifest.tsv']

        def place(helper_, app_, build):
            calls.append(('place', (helper_, app_, build), {}))
            (build / 'pipelines').mkdir(parents=True)
            return build / 'pipelines'

        self.place_game_data = mock.Mock()
        with mock.patch.object(package, 'clone', side_effect=lambda source, target: Path(target).parent.mkdir(parents=True, exist_ok=True)), \
                mock.patch.object(package, 'place_shader_data', return_value=True), \
                mock.patch.object(package, 'place_game_data', self.place_game_data), \
                mock.patch.multiple(bundle, compile_launcher=mock.DEFAULT, icon=mock.Mock(return_value=None),
                                    write_info=mock.DEFAULT, sign=mock.DEFAULT, verify_signature=mock.DEFAULT) as fake, \
                mock.patch.object(pipelines, 'warm_lists', side_effect=lists), \
                mock.patch.object(pipelines, 'mac_archive',
                                  side_effect=lambda *a, **k: calls.append(('archive', a, k)) or (helper if archive else None)), \
                mock.patch.object(pipelines, 'place', side_effect=place):
            package.assemble(app, work / 'build/odyssey-native')
        return package, work, app, game_build, helper, calls, fake

    def test_the_app_carries_the_lists_and_the_archive_made_from_them(self):
        package, work, app, game_build, helper, calls, fake = self.assemble()
        self.assertEqual(package.BUILD, work.resolve())
        work = package.BUILD   # the work folder as the module resolves it (/private/var for /var)
        self.assertEqual([c[0] for c in calls], ['lists', 'archive', 'place'])
        self.assertEqual(calls[0][1], (ROOT / 'games/odyssey/assets/shader_list.tsv', work / 'build/shader-seed', game_build,
                                       work / 'logs'))
        self.assertEqual(calls[1][1], (self.root / 'work/build/odyssey-native', 'rewritten/local', game_build,
                                       work / 'build/shader-seed', work, package.BUNDLE_ID, work / 'logs'))
        self.assertEqual(calls[1][2], {'cwd': work})
        self.assertEqual(calls[2][1], (helper, app, game_build))
        macos = app / 'Contents/MacOS'
        for name in ('pso_title.tsv', 'pso_manifest.tsv', 'pipelines'):
            with self.subTest(link=name):
                self.assertEqual(os.readlink(macos / name), f'../Resources/game/build/{name}')
                self.assertTrue((macos / name).exists(), 'the link resolves inside the app')
        fake['sign'].assert_called_once_with(app, package.BUNDLE_ID, deep=False)
        self.place_game_data.assert_called_once_with(app, app / 'Contents/Resources/game')   # the image: GameData bundle

    def test_without_an_archive_no_pipelines_link(self):
        *_, app, game_build, helper, calls, fake = self.assemble(archive=False)
        self.assertEqual([c[0] for c in calls], ['lists', 'archive'])
        self.assertFalse(os.path.lexists(app / 'Contents/MacOS/pipelines'))
        self.assertTrue((app / 'Contents/MacOS/pso_manifest.tsv').exists())

    def test_the_old_export_and_rename_are_gone(self):
        text = (ROOT / 'games/odyssey/scripts/package_native_app.py').read_text()
        for old in ('"export"', '"rename"', 'pso_shared_title.tsv', 'shader-seed.aliases.tsv', 'def package_warm_lists'):
            self.assertNotIn(old, text)


if __name__ == '__main__':
    unittest.main()
