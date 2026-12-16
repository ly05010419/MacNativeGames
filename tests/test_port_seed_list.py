"""A port's update translates the new bind states of a grown shader list, as Tears of the Kingdom's express update does
(update_runtime.py list_adds_shaders; user 2026-11-17: "极速更新也要补新着色器"; user 2026-12-09: "统一 以后 不要问我 必须和
塞尔达 统一！！！"). On 2026-12-09 Mario Kart 8 Deluxe's express update never ran its seed step: its seed, made before its
list, lacked the list's two integer colour output variants, so the warm-up lists named the float ones and both pipelines
failed to build ("output of type float4 is not compatible with a MTLPixelFormatRGBA32Uint color attachment"). Super Mario
Odyssey's update skipped its seed the same way, and its full build kept any seed it found; Echoes of Wisdom's update ran
no seed step either. (Mario Kart 8 Deluxe's own test: tests/test_port_pipelines.py.)"""
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Temp(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='port-seed-list-'))
        self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)


class OdysseySeed(Temp):
    """scripts/build_odyssey.py shader_seed: step 7 of the full build, and of the update."""

    def setUp(self):
        super().setUp()
        self.build = load(ROOT / 'games/odyssey/scripts/build_odyssey.py', 'odyssey_build_seed_test')
        self.work = self.root / 'work'
        self.seed = self.work / 'build/shader-seed'

    def made_with(self, sha, chain=None):
        """A finished seed (its manifest names the chain and its files, each there) made with the list of digest sha."""
        self.seed.mkdir(parents=True, exist_ok=True)
        (self.seed / ('a' * 64 + '.variants')).write_text('[]')
        (self.seed / 'seed-manifest.json').write_text(json.dumps({
            'chain': chain or self.build.runtime_chain(), 'files': {'a' * 64 + '.variants': '0' * 64}, 'shader_list_sha256': sha}))

    def steps(self, **kw):
        """The tools shader_seed runs: 'prepare' (a seed made or brought up to the list), 'rules', 'libraries'."""
        calls = []
        def run(cmd, env=None, cwd=None):
            words = [str(c) for c in cmd]
            if words[1].endswith('prepare_odyssey_shader_seed.py'):
                calls.append('rules' if '--rules' in words else 'salvage' if '--salvage' in words else 'prepare')
            elif words[1].endswith('precompile_cached_shaders.py'):
                calls.append('libraries')
            else:
                self.fail(f'unexpected tool {words}')
            self.assertEqual(env.get('ODYSSEY_WORK'), str(self.work))
        with mock.patch.object(self.build, 'run', side_effect=run):
            self.build.shader_seed(sys.executable, self.work, 2, '/Applications/Xcode.app/Contents/Developer', **kw)
        return calls

    def test_the_list_is_the_game_s(self):
        self.assertEqual(self.build.LIST, ROOT / 'games/odyssey/assets/shader_list.tsv')
        listed = hashlib.sha256(self.build.LIST.read_bytes()).hexdigest()
        self.assertEqual(self.build.list_sha256(), listed)

    def test_a_seed_of_this_list_is_kept(self):
        self.made_with(self.build.list_sha256())
        self.assertTrue(self.build.seed_list_current(self.seed))
        self.assertEqual(self.steps(), ['libraries'])
        self.assertEqual(self.steps(update=True), ['libraries'])

    def test_a_grown_list_is_translated_in_the_full_build_and_the_update(self):
        for update in (False, True):
            with self.subTest(update=update):
                self.made_with('f' * 64)
                self.assertFalse(self.build.seed_list_current(self.seed))
                self.assertEqual(self.steps(update=update), ['prepare', 'rules', 'libraries'])
                self.made_with(None)   # a seed made before the list recorded nothing
                self.assertEqual(self.steps(update=update), ['prepare', 'rules', 'libraries'])

    def test_the_chain_is_the_runtime_s(self):
        header = (ROOT / 'games/odyssey/third_party/d2r_gfx/gfx/nvn/dmsh_chain.h').read_text()
        self.assertIn(f'#define DMSH_CHAIN "{self.build.runtime_chain()}"', header)

    def test_a_seed_of_another_chain_or_incomplete_is_made_whole_again(self):
        """As Mario Kart 8 Deluxe's step_shaders (seed_ready): the runtime would refuse it on import, and the update's
        seed tool too would keep it (its translations are of the other chain)."""
        for update in (False, True):
            for broken in ('chain', 'file'):
                with self.subTest(update=update, broken=broken):
                    self.made_with(self.build.list_sha256(), chain='another-chain' if broken == 'chain' else None)
                    if broken == 'file':
                        (self.seed / ('a' * 64 + '.variants')).unlink()
                    self.assertFalse(self.build.seed_ready(self.seed))
                    calls = []   # each tool run, with whether the old seed was still there
                    def run(cmd, env=None, cwd=None):
                        words = [str(c) for c in cmd]
                        name = (('rules' if '--rules' in words else 'prepare')
                                if words[1].endswith('prepare_odyssey_shader_seed.py') else 'libraries')
                        calls.append((name, self.seed.exists()))
                    with mock.patch.object(self.build, 'run', side_effect=run):
                        self.build.shader_seed(sys.executable, self.work, 2, '/Developer', update=update)
                    # the old seed removed first, then every shader translated (the stand-in tools write nothing)
                    self.assertEqual(calls, [('prepare', False), ('rules', False), ('libraries', False)])

    def test_no_seed(self):
        self.assertEqual(self.steps(), ['prepare', 'rules', 'libraries'])   # a full build makes the whole seed
        self.assertEqual(self.steps(update=True), [])   # a work folder built with --skip-seed stays without one
        self.made_with('f' * 64)
        self.assertEqual(self.steps(skip=True), [])

    def test_the_full_build_takes_it(self):
        text = (ROOT / 'games/odyssey/scripts/build_odyssey.py').read_text()
        self.assertIn('shader_seed(py, work, args.jobs, args.developer_dir, skip=args.skip_seed)', text)
        self.assertNotIn('seed already prepared")\n    else:', text)


class OdysseyUpdate(Temp):
    """games/odyssey/build.py update: the seed step between the runtime (whose step builds the translator the seed tool
    runs) and the app."""

    def test_the_update_runs_the_seed_step_after_the_runtime(self):
        game = load(ROOT / 'games/odyssey/build.py', 'odyssey_launcher_build_test')
        work, app = self.root / 'work', self.root / 'Super Mario Odyssey.app'
        calls = []
        def run(cmd, cwd=None, env=None):
            words = [str(c) for c in cmd]
            calls.append('tables' if words[1].endswith('prepare_runtime.py') else
                         'runtime' if words[0] == 'make' else 'app' if words[1].endswith('package_native_app.py') else words)
            return subprocess.CompletedProcess(cmd, 0)
        seeded = []
        script = types.SimpleNamespace(shader_seed=lambda *a, **k: (calls.append('seed'), seeded.append((a, k))),
                                       spirv_cross=lambda work: False)   # step 6's spirv-cross (test_launcher_odyssey)
        with mock.patch.object(game.adapter, 'update_in_venv', return_value=(app, work, sys.executable)), \
                mock.patch.object(game.adapter, 'stage'), mock.patch.object(game, 'say'), \
                mock.patch.object(game.subprocess, 'run', side_effect=run), \
                mock.patch.object(game, 'build_script', return_value=script):
            game.update(app, work)
        self.assertEqual(calls, ['tables', 'runtime', 'seed', 'app'])
        (py, seed_work, jobs, developer), options = seeded[0]
        self.assertEqual((seed_work, options), (work, {'update': True}))


class EchoesOfWisdom(Temp):
    """games/eow/build.py update: make shader-seed when the list grew since the seed was made (its manifest's
    shader_list_sha256, which scripts/prepare_shader_seed.py writes); the full build makes the seed every time."""

    def setUp(self):
        super().setUp()
        self.game = load(ROOT / 'games/eow/build.py', 'eow_launcher_build_test')
        self.work = self.root / 'work'
        (self.work / 'build/shader-seed').mkdir(parents=True)

    def update_with(self, sha):
        (self.work / 'build/shader-seed/seed-manifest.json').write_text(json.dumps({'shader_list_sha256': sha}))
        calls = []
        app = self.root / 'The Legend of Zelda Echoes of Wisdom.app'
        with mock.patch.object(self.game.adapter, 'update_in_venv', return_value=(app, self.work, sys.executable)), \
                mock.patch.object(self.game, 'say'), \
                mock.patch.object(self.game, 'host', side_effect=lambda work, python, seed=True: calls.append(('host', seed))), \
                mock.patch.object(self.game, 'package', side_effect=lambda *a, **k: calls.append(('package',))):
            self.game.update(app, self.work)
        return calls

    def test_the_seed_is_made_again_only_for_a_grown_list(self):
        listed = hashlib.sha256((ROOT / 'games/eow/assets/shader_list.tsv').read_bytes()).hexdigest()
        self.assertEqual(self.game.LIST, ROOT / 'games/eow/assets/shader_list.tsv')
        self.assertEqual(self.update_with(listed), [('host', False), ('package',)])
        self.assertEqual(self.update_with('f' * 64), [('host', True), ('package',)])
        self.assertEqual(self.update_with(None), [('host', True), ('package',)])   # a seed of before 2026-12-09

    def test_the_seed_tool_records_its_list(self):
        text = (ROOT / 'games/eow/scripts/prepare_shader_seed.py').read_text()
        body = text[text.index('\ndef prepare('):text.index('\ndef add_listed(')]
        self.assertIn('shader_list_sha256=file_digest(list_path)', body)


class AnimalCrossing(unittest.TestCase):
    """games/acnh/build.py: every build and update runs tools/prepare_shader_seed.py, which keeps the published seed while
    its inputs, translator, tool and list are the same (its identity names the list's SHA-256) and otherwise translates
    only what its translation cache lacks (games/acnh/tests/test_acnh_shader_seed.py SeedTranslationTests). Until
    2026-12-10 it translated no list row: 31 of the list's 546 render pipelines had no variant in the seed."""

    def test_every_build_and_update_runs_the_seed_step(self):
        text = (ROOT / 'games/acnh/build.py').read_text()
        self.assertIn("GAME / 'tools/prepare_shader_seed.py'", text[text.index('\ndef finish_app('):text.index('\ndef checked_work(')])
        self.assertIn('finish_app(', text[text.index('\ndef update('):text.index('\ndef main(')])

    def test_the_seed_tool_records_its_list(self):
        seed = load(ROOT / 'games/acnh/tools/prepare_shader_seed.py', 'acnh_seed_list_test')
        self.assertEqual(seed.LIST, ROOT / 'games/acnh/assets/shader_list.tsv')
        with mock.patch.object(seed, 'code_digest', return_value='translator'):
            ident = seed.identity('romfs', Path('totk_xlate'), seed.LIST)
        self.assertEqual(ident['shader_list_sha256'], hashlib.sha256(seed.LIST.read_bytes()).hexdigest())


class OdysseySeedRecord(unittest.TestCase):
    def test_the_seed_tool_records_the_digests_after_its_last_finish(self):
        """As Mario Kart 8 Deluxe's tool (tests/test_port_shader_data.py MarioKartSeedTool): finish() writes every variant
        index again after seed.prepare recorded them, so packaging would read them all again."""
        text = (ROOT / 'games/odyssey/scripts/prepare_odyssey_shader_seed.py').read_text()
        body = text[text.index('\ndef main():'):]
        self.assertGreater(body.index('seed.record_verified(a.output'), body.index('finish(a.output, seed.CHAIN)'))


if __name__ == '__main__':
    unittest.main()
