"""The checks every port of the third batch MNG Launcher builds (2026-12-01: Pokémon Violet, Pokémon Legends: Arceus, Unicorn
Overlord, Bayonetta 3, Astral Chain, Luigi's Mansion 3, Persona 5 Royal) shares, as tests/test_launcher_ot0.py and
test_launcher_ori.py check theirs: its files are told by their title IDs, what its build refuses is refused before the
build with the reason, the fonts are asked for and passed only when the game reads them, the build runs
games/<game>/build.py with the launcher's arguments, the app is found by its bundle ID and named as the build names it,
update_runtime.py answers a full build while its work folder holds nothing, and its pages are the ones
tools/builder/games.py gives it.

Each tests/test_launcher_<game>.py subclasses PortCase with the game's facts and adds what is its own. The builds
themselves (their steps, checks and signing) are tested in tests/test_<game>_build.py, their express updates there or in
tests/test_<game>_update.py."""
import contextlib
import importlib.util
import io
from pathlib import Path
import plistlib
import shutil
import sys
import tempfile
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.builder import games, saves, storage  # noqa: E402
from tools.builder_jobs import build_job, classify, installed, repo, tabs  # noqa: E402


def load_build(game):
    spec = importlib.util.spec_from_file_location(f'{game}_launcher_build_test', ROOT / f'games/{game}/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class NoWorkFolder:
    """A mixin for unittest.TestCase: an app whose work folder is gone has nothing it could be made from again, so plan()
    answers a full build and an update stops with the same reason before it begins anything."""
    GAME = DISPLAY = VERSION = ''

    def test_without_its_work_folder_it_takes_a_full_build(self):
        import update_runtime
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp, ignore_errors=True)
        app = tmp / f'{repo.GAMES[self.GAME]}.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': f'org.macnativegames.{self.GAME}', 'CFBundleShortVersionString': self.DISPLAY,
            'MNGWorkFolder': str(tmp / 'work')}))
        answer = update_runtime.plan(app)
        self.assertEqual((answer['kind'], answer['game'], answer['version']), ('full', self.GAME, self.VERSION))
        self.assertEqual(answer['work'], str(tmp / 'work'))
        with self.assertRaises(update_runtime.BuildError) as refused, contextlib.redirect_stdout(io.StringIO()):
            update_runtime.main([str(app)])
        for said in (answer['reason'], str(refused.exception)):
            self.assertIn('a full build is required', said)
        self.assertEqual([p.name for p in tmp.iterdir()], [app.name])


class PortCase(NoWorkFolder):
    """A mixin for unittest.TestCase: the class attributes are the game's facts, read from its build.py and README."""
    GAME = ''
    BASE = UPDATE = ''        # title IDs
    UPDATE_VERSION = 0        # the title version of the update its build takes
    SUPPORTED = None          # classify._supported: the title versions taken, or None (the build checks by hash)
    DISPLAY = ''              # the app's CFBundleShortVersionString
    VERSION = ''              # update_runtime.plan's version for it
    CARD_HOLDS_UPDATE = False   # a card image may hold the update (no --update then)
    ADDONS = False            # it takes add-ons
    READS_FONTS = True        # an NSP without fonts gets MNG Launcher's open-source ones
    FONTS_PASSED = True       # the fonts dropped reach its build
    DATA = None               # its data folder in Application Support/MacNativeGames, or None (no pages)
    PAGES = ()
    PROFILE_ENV = 'TOTK_PROFILE_DIR'
    SHADER_ENV = ('TOTK_SHADER_CACHE',)
    SIGNED_IN = ''            # the file whose codesign names the bundle ID
    SIGN_MARKS = ()           # what that file says instead, when it signs through tools/port_app/bundle.sign

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)

    def item(self, name, role, title, version=0):
        """A dropped file of this game (classify reads only its name and modification time here)."""
        (self.tmp / name).write_bytes(b'PFS0')
        return classify.Item(str(self.tmp / name), role, game=self.GAME, title=title, version=version)

    def plan(self, *items):
        with mock.patch.object(classify, 'no_metal_compiler', return_value=True):   # none of them needs it
            return classify._plan(list(items))

    @staticmethod
    def own(plan):
        """The plan's blocks besides the keys' (no keys are dropped here)."""
        return [b for b in plan.blocks if b not in plan.keys_problems]

    @staticmethod
    def fonts():
        return classify.Item('/fonts', 'fonts')

    def base_and_update(self, *more):
        return self.plan(self.item('base.nsp', 'base', self.BASE),
                         self.item('update.nsp', 'update', self.UPDATE, self.UPDATE_VERSION), *more)

    # --- the files ------------------------------------------------------------------------------------------------------

    def test_titles_and_versions(self):
        self.assertEqual(repo.game_of_title(self.BASE), self.GAME)
        self.assertEqual(repo.game_of_title(self.UPDATE), self.GAME)
        self.assertEqual(classify._supported(self.GAME), self.SUPPORTED)
        self.assertNotIn(self.GAME, classify.METAL_GAMES)   # no step compiles a Metal library
        self.assertIn(self.GAME, build_job.PORTS)

    def test_a_base_with_its_update_is_built(self):
        good = self.base_and_update(self.fonts())
        self.assertEqual(self.own(good), [])
        self.assertEqual((good.game, good.update_version), (self.GAME, self.UPDATE_VERSION))

    def test_a_base_without_its_update_is_refused_with_the_reason(self):
        alone = self.own(self.plan(self.item('base.nsp', 'base', self.BASE), self.fonts()))
        self.assertTrue(any(' update (NSP) next to the base game' in b or '更新（NSP）' in b for b in alone), alone)
        card = self.own(self.plan(self.item('card.xci', 'base', self.BASE), self.fonts()))
        if self.CARD_HOLDS_UPDATE:
            self.assertEqual(card, [])   # the build takes the update from the card
        else:
            self.assertTrue(card, 'a card image without the update NSP')

    def test_another_update_is_refused_when_its_version_is_pinned(self):
        other = self.plan(self.item('base.nsp', 'base', self.BASE), self.item('other.nsp', 'update', self.UPDATE, 1 << 24),
                          self.fonts())
        if self.SUPPORTED is None:   # its build tells the update by its code hashes
            self.assertEqual(self.own(other), [])
        else:
            self.assertTrue(any('another version' in b or '别的版本' in b for b in self.own(other)), other.blocks)

    def test_add_ons(self):
        dlc = self.item('dlc.nsp', 'dlc', f'{int(self.BASE, 16) + 0x1001:016X}')
        blocks = self.own(self.base_and_update(dlc, self.fonts()))
        if self.ADDONS:
            self.assertEqual(blocks, [])
        else:
            self.assertTrue(any('add-on' in b or '附加内容' in b for b in blocks), blocks)

    def test_fonts(self):
        """An NSP holds no system fonts: the open-source ones only for a game that reads them (classify.NO_SYSTEM_FONTS)."""
        self.assertEqual(self.base_and_update().open_fonts, self.READS_FONTS)
        self.assertEqual(self.GAME in classify.NO_SYSTEM_FONTS, not self.READS_FONTS)
        self.assertEqual(self.GAME in build_job.NO_FONTS_PASSED, not self.FONTS_PASSED)

    # --- the build ------------------------------------------------------------------------------------------------------

    def test_the_build_command(self):
        p = {'game': self.GAME, 'base': '/g.nsp', 'update': '/u.nsp', 'keys': '/prod.keys', 'fonts': '/fonts',
             'firmware': None, 'blocks': []}
        script, argv, work, out, kind, game = build_job.command({'plan': p, 'output_dir': str(self.tmp),
                                                                 'work_root': str(self.tmp)})
        self.assertEqual(script, ROOT / f'games/{self.GAME}/build.py')
        self.assertEqual((kind, game, out.name, argv[0]), ('full', self.GAME, f'{repo.GAMES[self.GAME]}.app', '/g.nsp'))
        self.assertEqual(argv[argv.index('-k') + 1], '/prod.keys')
        self.assertEqual(argv[argv.index('--update') + 1], '/u.nsp')
        self.assertEqual('--shared-fonts' in argv, self.FONTS_PASSED)
        self.assertEqual(argv[argv.index('--work') + 1], str(self.tmp / self.GAME))
        self.assertEqual(argv[argv.index('-o') + 1], str(out))
        self.assertFalse(build_job.same_version(p, {'game': self.GAME, 'version': self.VERSION}))

    def test_app_identity_and_signature(self):
        build = load_build(self.GAME)
        bundle = f'org.macnativegames.{self.GAME}'
        self.assertEqual(build.APP_NAME, repo.GAMES[self.GAME])
        self.assertEqual(build.BUNDLE_ID, bundle)
        self.assertIn(bundle, installed.bundle_ids())
        import update_runtime
        self.assertEqual(update_runtime.STANDALONE[bundle], self.GAME)
        self.assertIn(self.DISPLAY, update_runtime.PORT_VERSIONS[self.GAME])
        text = (ROOT / self.SIGNED_IN).read_text()
        for mark in self.SIGN_MARKS or (f'designated => identifier "{bundle}"',):
            self.assertIn(mark, text)

    # --- the pages ------------------------------------------------------------------------------------------------------

    def test_the_pages(self):
        app = self.tmp / f'{repo.GAMES[self.GAME]}.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': f'org.macnativegames.{self.GAME}'}))
        home = self.tmp / 'home'
        if not self.PAGES:
            self.assertNotIn(self.GAME, games.PAGES)
            self.assertNotIn(self.GAME, games.PAGE_GAMES)
            with self.assertRaises(tabs.TabError):
                tabs.context(app, home)
            return
        self.assertEqual(games.PAGES[self.GAME], self.PAGES)
        ctx = tabs.context(app, home)
        self.assertEqual(ctx.spec.id, self.GAME)
        self.assertEqual(ctx.data_dir, home / f'Library/Application Support/MacNativeGames/{self.DATA}')
        self.assertEqual(saves.PROFILE_ENV[self.GAME], self.PROFILE_ENV)
        for tab in tabs.TABS:
            answer = tabs.call(tab, 'state', app, home=home)
            self.assertEqual(answer['ok'], tab in self.PAGES, (tab, answer))
        found = tabs.call('saves', 'state', app, home=home)['result']['sources'][0]
        self.assertEqual(found['path'], str(ctx.data_dir / 'profile'))
        if 'storage' in self.PAGES:
            self.assertEqual(storage.SHADER_ENV[self.GAME], self.SHADER_ENV)
            self.assertEqual(storage.shader_dir(ctx.spec, home, environ={}), ctx.data_dir / 'shader-cache')
        else:
            self.assertNotIn(self.GAME, storage.SHADER_ENV)
        for version in ctx.spec.versions:
            if version.manifest:
                self.assertTrue((ROOT / ctx.spec.assets_dir / version.manifest).is_file(), version)
