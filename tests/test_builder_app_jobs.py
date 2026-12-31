"""The drag-and-drop builder's job layer (tools/builder_jobs): what a dropped file is, the plan, the progress record and a
whole build run against a stand-in build_app.py (events, a failure, a cancel)."""
import dataclasses
import importlib.util
import io
import json
import os
import plistlib
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import textwrap
import time
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.builder_jobs import build_job, checks, classify, history, installed, old_sources, repo, shared  # noqa: E402
from tools.builder_jobs.events import Emitter  # noqa: E402
sys.path.insert(0, str(ROOT / 'tests'))
import switch_packages as sp  # noqa: E402

KEYS = sp.keys_text()   # a game file's game is read from its content metas with these (tests/test_launcher_identify.py)


class Classify(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def roles(self, *paths):
        return {Path(i.path).name: (i.role, i.game, i.version) for i in classify.classify(paths)}

    def keys(self):
        path = self.dir / 'prod.keys'
        path.write_text(KEYS)
        return path

    def test_files_by_their_title_ids_and_versions(self):
        sp.nsp(self.dir / 'TOTK [0100F2C0115B6000][v0].nsp', [('0100F2C0115B6000', 'base', 0)])
        sp.nsp(self.dir / 'v1.4.3 [0100F2C0115B6800][v720896][UPD].nsp', [('0100F2C0115B6800', 'update', 720896)])
        sp.nsp(self.dir / '1.9.0 01007EF00011E800.nsz', [('01007EF00011E800', 'update', 1114112)])
        self.keys()
        (self.dir / 'title.keys').write_text('x = 00\n')
        (self.dir / '._prod.keys').write_text('resource fork')
        got = self.roles(self.dir)
        self.assertEqual(got['TOTK [0100F2C0115B6000][v0].nsp'], ('base', 'totk', 0))
        self.assertEqual(got['v1.4.3 [0100F2C0115B6800][v720896][UPD].nsp'], ('update', 'totk', 720896))
        self.assertEqual(got['1.9.0 01007EF00011E800.nsz'], ('update', 'botw', 1114112))
        self.assertEqual(got['prod.keys'][0], 'keys')
        self.assertEqual(got['title.keys'][0], 'ignored')
        self.assertNotIn('._prod.keys', got)

    def test_keys_without_header_key_and_empty_files(self):
        (self.dir / 'prod.keys').write_text('titlekek_00 = ' + '00' * 16 + '\n')
        (self.dir / 'empty [0100F2C0115B6000].xci').write_bytes(b'')
        got = self.roles(self.dir)
        self.assertEqual(got['prod.keys'][0], 'ignored')
        self.assertEqual(got['empty [0100F2C0115B6000].xci'][0], 'ignored')

    def test_a_switch_2_dump_by_its_npdm(self):
        exefs = self.dir / 'dump/updates/458752/exefs'
        exefs.mkdir(parents=True)
        npdm = bytearray(0x200)
        npdm[:4] = b'META'
        npdm[0x70:0x78] = (0x100).to_bytes(4, 'little') + (0x40).to_bytes(4, 'little')
        npdm[0x100:0x104] = b'ACI0'
        npdm[0x110:0x118] = int('040074A01BF12000', 16).to_bytes(8, 'little')
        (exefs / 'main.npdm').write_bytes(bytes(npdm))
        self.assertEqual(self.roles(self.dir / 'dump')['dump'][0], 'ignored')   # an empty romfs: nothing to build from
        self.assertIn('romfs', classify.classify([self.dir / 'dump'])[0].note)
        romfs = exefs.parent / 'romfs/a/b'
        romfs.mkdir(parents=True)
        (romfs / '.DS_Store').write_bytes(b'x')
        self.assertEqual(self.roles(self.dir / 'dump')['dump'][0], 'ignored')
        (romfs / 'file.bin').write_bytes(b'x')
        self.assertEqual(self.roles(self.dir / 'dump')['dump'], ('ns2_dump', 'dkb', None))

    def test_plan_picks_the_newest_supported_update_and_needs_keys_and_fonts(self):
        base = sp.nsp(self.dir / 'TOTK [0100F2C0115B6000][v0].nsp', [('0100F2C0115B6000', 'base', 0)])
        old = sp.nsp(self.dir / 'TOTK [0100F2C0115B6800][v131072].nsp', [('0100F2C0115B6800', 'update', 131072)])   # 1.1.0: not built
        new = sp.nsp(self.dir / 'TOTK [0100F2C0115B6800][v393216].nsp', [('0100F2C0115B6800', 'update', 393216)])   # 1.2.1
        p = classify.plan(classify.classify([base, old, new, self.keys()]))
        self.assertEqual((p.game, p.base, p.update), ('totk', str(base.resolve()), str(new.resolve())))
        self.assertTrue(p.open_fonts and not any('system fonts' in b for b in p.blocks))   # an NSP has none: the open ones, silently (2026-11-20)
        self.assertTrue(any(old.name in n for n in p.notes))
        sp.nsp(base, [('0100F2C0115B6000', 'base', 0)], tickets=['0100F2C0115B6000'])   # without keys: its ticket's game
        p = classify.plan(classify.classify([base]))
        self.assertEqual(p.game, 'totk')
        self.assertTrue(any('no keys' in b for b in p.blocks))

    def test_messages_follow_the_window_s_language(self):
        u = sp.nsp(self.dir / 'u.nsp', [('0100F2C0115B6800', 'update', 720896)])
        keys = self.keys()
        with mock.patch.dict(os.environ, {'MNG_LANG': 'zh'}):
            self.assertIn('还没有游戏本体', classify.plan(classify.classify([u, keys])).blocks[0])
        with mock.patch.dict(os.environ, {'MNG_LANG': 'en'}):
            self.assertIn('no game', classify.plan(classify.classify([u, keys])).blocks[0])

    def test_a_breath_of_the_wild_card_takes_the_open_fonts_too(self):
        card = sp.xci(self.dir / 'BotW.xci', [('01007EF00011E000', 'base', 0), ('01007EF00011E800', 'update', 786432)])
        p = classify.plan(classify.classify([card, self.keys()]))
        self.assertEqual(p.game, 'botw')
        self.assertTrue(p.open_fonts)   # its card holds no fonts: the open ones, no block (user 2026-11-20)
        self.assertFalse(any('system fonts' in b or '系统字体' in b for b in p.blocks))

    def test_breath_of_the_wild_without_its_update_is_said_before_the_build(self):
        """17 reports in two days (2154 to 2308): the build started and stopped at "pass it with --update"."""
        base = sp.nsp(self.dir / 'base.nsp', [('01007EF00011E000', 'base', 0)])
        update = sp.nsp(self.dir / 'u.nsp', [('01007EF00011E800', 'update', 1114112)])
        card = sp.xci(self.dir / 'card.xci', [('01007EF00011E000', 'base', 0)])
        with mock.patch.dict(os.environ, {'MNG_LANG': 'en'}):
            def asked(*files):
                return [b for b in classify.plan(classify.classify([*files, self.keys()])).blocks if '1.9.0 update' in b]
            self.assertEqual(len(asked(base)), 1)
            self.assertNotIn('--update', asked(base)[0])
            self.assertEqual(asked(base, update), [])
            self.assertEqual(asked(card), [])   # its build reads what the card holds (identify_botw_card)

    def test_plan_refuses_two_games(self):
        a = sp.nsp(self.dir / 'a.nsp', [('0100F2C0115B6000', 'base', 0)])
        b = sp.nsp(self.dir / 'b.nsp', [('01007EF00011E000', 'base', 0)])
        p = classify.plan(classify.classify([a, b, self.keys()]))
        self.assertIsNone(p.game)
        self.assertIn('several games', p.blocks[0])

    def test_plan_without_a_base(self):
        u = sp.nsp(self.dir / 'u.nsp', [('0100F2C0115B6800', 'update', 720896)])
        p = classify.plan(classify.classify([u, self.keys()]))
        self.assertIn('an update alone', p.blocks[0])

    def test_a_game_the_window_has_no_case_for_asks_for_a_newer_launcher(self):
        """Newer code may build a game that came after the Launcher running it (user 2026-12-22), where its App would have
        no case to start it from. Not the command line, which has no cases, nor a game no Launcher lists (Cyberpunk 2077)."""
        items = {'botw': classify.classify([sp.nsp(self.dir / 'b.nsp', [('01007EF00011E000', 'base', 0)]), self.keys()]),
                 'cp77': [classify.Item('/c.nup', 'nup', game='cp77', title=classify.repo.CP77_TITLE)]}
        def asks(game, cases):
            with mock.patch.dict(os.environ, {'MNG_LANG': 'en', **({'MNG_LAUNCHER_GAMES': cases} if cases else {})}):
                p = classify.plan(items[game])
            self.assertEqual(p.game, game)
            return 'needs a newer MNG Launcher' in ' '.join(p.blocks[:1])
        self.assertTrue(asks('botw', 'oot,totk'))
        self.assertEqual([asks('botw', 'oot,totk,botw'), asks('botw', None), asks('cp77', 'oot,totk')], [False] * 3)

    def test_a_game_built_from_its_base_only_refuses_an_update_before_the_build(self):
        """TMNT builds its 1.0.0 base game only and its build takes no --update: an update dropped beside it is refused
        with the reason, never handed to the build (the site's report 113 of 2026-12-14: a 1.0.9 update, v589824, stopped
        games/tmnt/build.py on "unrecognized arguments: --update"). Every game whose builds take the base only is in
        classify.BASE_ONLY, so a new one cannot be left out."""
        base = sp.nsp(self.dir / 'TMNT [0100FE701475A000][v0].nsp', [('0100FE701475A000', 'base', 0)])
        update = sp.nsp(self.dir / 'TMNT v1.0.9 [0100FE701475A800][589824][UPD].nsp',
                        [('0100FE701475A800', 'update', 589824)])
        p = classify.plan(classify.classify([base, update, self.keys()]))
        self.assertEqual((p.game, p.update), ('tmnt', str(update.resolve())))
        self.assertIn(classify.BASE_ONLY['tmnt'][0], p.blocks)
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(build_job.Refused):
            build_job.command(dict(plan=dataclasses.asdict(p), output_dir=tmp, work_root='/w'))
        with mock.patch.dict(os.environ, {'MNG_LANG': 'zh'}):
            self.assertIn('只能打包 1.0.0 本体', ' '.join(classify.plan(classify.classify([base, update, self.keys()])).blocks))
        p = classify.plan(classify.classify([base, self.keys()]))
        self.assertEqual((p.game, p.update, p.blocks), ('tmnt', None, []))
        with tempfile.TemporaryDirectory() as tmp:
            script, argv, _, _, _, _ = build_job.command(dict(plan=dataclasses.asdict(p), output_dir=tmp, work_root='/w'))
        self.assertEqual(script, ROOT / 'games/tmnt/build.py')
        self.assertNotIn('--update', argv)
        # the builds the Launcher hands an update to with --update: games/<game>/build.py (build_app.py takes every update
        # and says which it needs; a Switch 2 game, tk2 among them, is built from its dump folder or .nup, never an NSP)
        base_only = {g for g in build_job.OWN_BUILDS if classify._supported(g) == {0}}
        self.assertEqual(base_only, set(classify.BASE_ONLY))


class Command(unittest.TestCase):
    PLAN = dict(game='totk', base='/g/b.xci', keys='/k/prod.keys', update='/g/u.nsp', update_version=720896, dlc=[],
                firmware=None, fonts='/f', blocks=[])

    def test_arguments(self):
        with tempfile.TemporaryDirectory() as tmp:
            script, argv, work, out, kind, game = build_job.command(dict(plan=self.PLAN, output_dir=tmp, work_root='/w'))
        self.assertEqual((script, kind, game), (repo.BUILD_APP, 'full', 'totk'))
        self.assertEqual(argv, ['/g/b.xci', '-k', '/k/prod.keys', '--update', '/g/u.nsp', '--shared-fonts', '/f',
                                '--work', '/w/totk', '-o', str(Path(tmp) / 'Tears of the Kingdom.app')])

    def test_without_a_work_root_the_one_folder_rule(self):
        with tempfile.TemporaryDirectory() as tmp:
            apps = Path(tmp) / 'Applications'
            _, argv, work, _, _, _ = build_job.command(dict(plan=self.PLAN, output_dir=str(apps), work_root=''))
        self.assertEqual(work, Path(tmp) / 'MacNativeGames-work/totk')   # build_app.default_work: beside the apps folder

    def app(self, tmp, work):
        app = Path(tmp) / 'Applications/Tears of the Kingdom.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'MNGWorkFolder': str(work)}))
        return app

    def test_an_installed_app_of_the_same_version_takes_the_express_update(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = self.app(tmp, Path(tmp) / 'w')
            up = dict(kind='express', game='totk', version='v143', work=str(Path(tmp) / 'w'))
            with mock.patch.object(build_job, 'express_plan', return_value=up):
                script, argv, work, out, kind, _ = build_job.command(dict(plan=self.PLAN, output_dir=str(app.parent), work_root='/w'))
        self.assertEqual((script, argv, kind, out), (repo.UPDATE_RUNTIME, [str(app)], 'express', app))

    def test_switch_2_files_beside_an_installed_app_take_the_express_update(self):
        """Bananza, Pokopia and the Nintendo Switch 2 Edition of Tears of the Kingdom are built of one update each
        (build_app.py NS2): their .nup, or a dump folder that holds that update, dropped beside an installed app of the
        game is the same build. Until 2026-12-11 Bananza's and Pokopia's were built again in full (their plan has no
        update_version: 0 was compared with 458752 / 655360). A dump folder of another update takes the full build,
        which refuses it (main_ns2), as before."""
        b = repo.build_app()
        for title, g in b.NS2.items():
            game, update = g['version'], g['update']
            with self.subTest(game), tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                self.assertEqual(repo.game_of_title(title), game)   # a plan's game is the table's version
                nup, dump, other = tmp / 'game.nup', tmp / 'dump', tmp / 'other'
                nup.write_bytes(b'')
                (dump / 'updates' / update / 'exefs').mkdir(parents=True)
                (other / 'updates' / str(int(update) + 65536) / 'exefs').mkdir(parents=True)
                self.assertTrue(b.ns2_holds_update(dump, update) and b.ns2_holds_update(nup, update))
                self.assertFalse(b.ns2_holds_update(other, update))

                app = tmp / f'Applications/{repo.GAMES[game]}.app'
                (app / 'Contents').mkdir(parents=True)
                (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'MNGWorkFolder': str(tmp / 'w')}))

                def run(base, kind='express'):
                    request = dict(plan=dict(game=game, base=str(base), keys=None, blocks=[]), output_dir=str(app.parent),
                                   work_root='/w')
                    up = dict(kind=kind, game=game, version=game, work=str(tmp / 'w'))
                    with mock.patch.object(build_job, 'express_plan', return_value=up):
                        return build_job.command(request)
                for base in (nup, dump):
                    script, argv, work, out, kind, _ = run(base)
                    self.assertEqual((script, argv, kind, out), (repo.UPDATE_RUNTIME, [str(app)], 'express', app))
                # a dump folder of another update; an app whose own update plan says full
                for base, plan_kind in ((other, 'express'), (nup, 'full')):
                    script, argv, work, out, kind, _ = run(base, plan_kind)
                    self.assertEqual((script, kind, work, argv[0]), (repo.BUILD_APP, 'full', tmp / 'w', str(base)))

    def test_another_version_or_an_unknown_one_takes_the_full_build_into_the_same_app(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = self.app(tmp, Path(tmp) / 'w')
            up = dict(kind='express', game='totk', version='v121', work=str(Path(tmp) / 'w'))
            for plan in (self.PLAN, dict(self.PLAN, update_version=None)):
                with mock.patch.object(build_job, 'express_plan', return_value=up):
                    script, argv, work, out, kind, _ = build_job.command(dict(plan=plan, output_dir=str(app.parent), work_root='/elsewhere'))
                self.assertEqual((script, kind, work), (repo.BUILD_APP, 'full', Path(tmp) / 'w'))   # the work folder the app records
                self.assertEqual(argv[-1], str(app))

    def test_an_update_of_an_installed_app_needs_no_files(self):
        for kind, extra in (('express', []), ('fast', ['--seed'])):
            with mock.patch.object(build_job, 'express_plan', return_value=dict(kind=kind, game='botw', work='/w/botw')):
                script, argv, work, out, k, game = build_job.command(dict(update='/A/Breath of the Wild.app'))
            self.assertEqual((script, argv, work, k, game),
                             (repo.UPDATE_RUNTIME, ['/A/Breath of the Wild.app'] + extra, Path('/w/botw'), kind, 'botw'))
        with mock.patch.object(build_job, 'express_plan', return_value=dict(kind='full', reason='other modules')), \
                self.assertRaisesRegex(build_job.Refused, 'other modules'):
            build_job.command(dict(update='/A/x.app'))

    def test_a_blocked_plan_is_refused(self):
        with self.assertRaises(build_job.Refused):
            build_job.command(dict(plan=dict(game='totk', base='/b', blocks=['no keys']), output_dir='/o', work_root='/w'))

    def test_a_dump_needs_no_keys(self):
        plan = dict(game='dkb', base='/d', keys='/k', blocks=[])
        _, argv, _, _, _, _ = build_job.command(dict(plan=plan, output_dir='/o', work_root='/w'))
        self.assertNotIn('-k', argv)


class Installed(unittest.TestCase):
    def test_half_made_replaced_and_trashed_copies_are_left_out(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ('A.app', 'A.app.partial', 'A.app.replaced-12', '.Trash/A.app'):
                (Path(tmp) / name / 'Contents').mkdir(parents=True)
                (Path(tmp) / name / 'Contents/Info.plist').write_bytes(b'')
            self.assertEqual([n for n in ('A.app', 'A.app.partial', 'A.app.replaced-12', '.Trash/A.app')
                              if installed.usable(str(Path(tmp) / n))], ['A.app'])

    def test_apps_are_asked_for_by_bundle_id_quickly(self):
        # LaunchServices by bundle ID, not a dump of every app this Mac knows (that took 4.9 s, user 2026-11-12)
        start = time.monotonic()
        found = installed.registered({'com.apple.finder'})
        self.assertIn('/System/Library/CoreServices/Finder.app', found)
        self.assertLess(time.monotonic() - start, 2.0)
        self.assertEqual(installed.registered({'org.macnativegames.nothing-has-this'}), [])

    def test_every_game_s_bundle_is_looked_for(self):
        ids = installed.bundle_ids()
        for bundle in ('org.macnativegames.totk', 'org.macnativegames.botw', 'org.macnativegames.oot'):
            self.assertIn(bundle, ids)

    def test_the_launcher_s_own_list_comes_first_and_keeps_its_games(self):
        # user 2026-11-18: "launcher 要自己 记住 不是靠 macOS 的应用索引 ... 优先自己记住，然后 靠 macOS 的应用索引"; that day
        # LaunchServices named Tears of the Kingdom but not the Odyssey, Animal Crossing and Echoes of Wisdom next to it
        with tempfile.TemporaryDirectory() as tmp:
            def make(rel, bundle):
                app = Path(tmp) / rel
                (app / 'Contents').mkdir(parents=True)
                (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': bundle}))
                return os.path.realpath(app)
            totk = make('games/Tears of the Kingdom.app', 'org.macnativegames.totk')
            odyssey = make('games/Super Mario Odyssey.app', 'org.macnativegames.odyssey')
            oot = make('elsewhere/Ocarina of Time.app', 'org.macnativegames.oot')
            botw = make('third/Breath of the Wild.app', 'org.macnativegames.botw')
            make('games/Other.app', 'com.example.other')
            known, last = Path(tmp) / 'known-apps.json', Path(tmp) / 'installed.json'
            last.write_text(json.dumps({'apps': [{'app': oot}]}))
            self.assertEqual(installed.known_apps(known, last), [oot])          # a first list from the window's last one
            known.write_text(json.dumps({'apps': [oot, '/Volumes/not-connected/Old.app']}))
            asked = []
            plan = lambda app, python: {'game': Path(app).stem, 'kind': 'express'}
            def macos(ids):
                asked.append(True)
                return [totk]                                                  # macOS leaves out what it leaves out
            with mock.patch.object(installed, 'registered', side_effect=macos), \
                 mock.patch.object(installed, 'plan', side_effect=plan):
                found = sorted(a['app'] for a in installed.apps(known_file=known))
            self.assertEqual(found, sorted([totk, odyssey, oot]))
            kept = json.loads(known.read_text())['apps']
            self.assertEqual(kept[:2], [oot, '/Volumes/not-connected/Old.app'])  # its own list first; a disk not connected stays
            self.assertEqual(sorted(kept[2:]), sorted([totk, odyssey]))
            with mock.patch.object(installed, 'registered', return_value=[]), \
                 mock.patch.object(installed, 'plan', side_effect=plan):          # macOS forgets them all: still found
                self.assertEqual(sorted(a['app'] for a in installed.apps(known_file=known)), sorted([totk, odyssey, oot]))
            installed.remember([botw], known)                                  # a build adds its app
            shutil.rmtree(Path(tmp) / 'elsewhere/Ocarina of Time.app')          # a deleted app leaves the list
            installed.remember([], known)
            kept = json.loads(known.read_text())['apps']
            self.assertIn(botw, kept)
            self.assertNotIn(oot, kept)

    def test_an_app_taken_off_the_list_stays_off_until_a_build_into_it(self):
        # user 2026-12-13 "去掉": the other copies of a game, which share one user data folder with the copy played. Taking
        # them out of known-apps.json did not last: macOS (LaunchServices) and the folder next to a listed app found them again
        # at the next look, and the look wrote them back
        with tempfile.TemporaryDirectory() as tmp:
            def make(rel, bundle):
                app = Path(tmp) / rel
                (app / 'Contents').mkdir(parents=True)
                (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': bundle}))
                return os.path.realpath(app)
            keep = make('keep/Tears of the Kingdom.app', 'org.macnativegames.totk')
            copy = make('copies/Tears of the Kingdom.app', 'org.macnativegames.totk')
            other = make('copies/Super Mario Odyssey.app', 'org.macnativegames.odyssey')   # its folder is looked in
            known = Path(tmp) / 'known-apps.json'
            known.write_text(json.dumps({'apps': [keep, copy, other]}))
            plan = lambda app, python: {'game': Path(app).stem, 'kind': 'express'}
            look = lambda: sorted(a['app'] for a in installed.apps(known_file=known))
            with mock.patch.object(installed, 'registered', return_value=[copy]), \
                 mock.patch.object(installed, 'plan', side_effect=plan):
                self.assertEqual(look(), sorted([keep, copy, other]))
                self.assertEqual(installed.forget([copy], known), [copy])
                self.assertNotIn(copy, json.loads(known.read_text())['apps'])
                self.assertEqual(look(), sorted([keep, other]))    # macOS and the folder next to the Odyssey find it: off
                self.assertNotIn(copy, json.loads(known.read_text())['apps'])
                self.assertTrue((Path(copy) / 'Contents/Info.plist').is_file())   # only the list changed
                known.write_text(json.dumps({'apps': [keep, copy, other]}))   # an older Launcher's look wrote it back
                self.assertEqual(look(), sorted([keep, other]))
                installed.remember([copy], known)                  # a build into it puts it back
                self.assertEqual(look(), sorted([keep, copy, other]))
                self.assertEqual(installed.removed_apps(known), [])
            with self.assertRaises(ValueError):                    # a typo is not taken off silently
                installed.forget([str(Path(tmp) / 'copies/Tears of the Kingdon.app')], known)

    def test_an_app_whose_folder_went_too_leaves_the_list_while_its_disk_is_connected(self):
        # 2026-12-13: a test copy deleted with its whole folder (mac-win/unify-smoke/acnh-smoke.app) stayed in the list as
        # if its disk were not connected; only a disk that is not mounted keeps its apps remembered
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'smoke/copy.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.totk'}))
            real = os.path.realpath(app)
            known = Path(tmp) / 'known-apps.json'
            unplugged = '/Volumes/mng-test-disk-not-connected/Games/Old.app'
            known.write_text(json.dumps({'apps': [real, unplugged]}))
            shutil.rmtree(Path(tmp) / 'smoke')                    # the app and the folder it was in
            self.assertTrue(installed.gone(real))
            self.assertFalse(installed.gone(unplugged))
            installed.remember([], known)
            self.assertEqual(json.loads(known.read_text())['apps'], [unplugged])

    def test_one_folder_spelled_two_ways_is_one_app(self):
        # 2026-12-13: the window listed TotK-smoke.app and totk-smoke.app (one folder on a case-insensitive volume), and
        # Pokémon Pokopia.app with é composed and decomposed (one folder on APFS), each twice
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'keep/Pokémon Pokopia.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.pokopia'}))
            real = os.path.realpath(app)
            spelled = [real, real.replace('Pokémon', 'Pokémon'), real.replace('Pokopia.app', 'POKOPIA.app')]
            spelled = [s for s in spelled if os.path.isdir(s)]     # a case-sensitive volume has fewer spellings
            known = Path(tmp) / 'known-apps.json'
            known.write_text(json.dumps({'apps': spelled}))
            plan = lambda app, python: {'game': 'pkp', 'kind': 'express'}
            with mock.patch.object(installed, 'registered', return_value=spelled), \
                 mock.patch.object(installed, 'plan', side_effect=plan):
                self.assertEqual([a['app'] for a in installed.apps(known_file=known)], [real])
            self.assertEqual(json.loads(known.read_text())['apps'], [real])
            installed.remember(spelled, known)
            self.assertEqual(json.loads(known.read_text())['apps'], [real])


class StepCounter(unittest.TestCase):
    def setUp(self):
        self.logs = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.logs)
        self.steps = build_job.Steps(self.logs, 0)
        self.log = self.logs / 'compute-pipelines.log'

    def test_the_counter_stays_while_other_lines_fill_the_end_of_the_log(self):
        self.assertIsNone(self.steps.count('compute-pipelines'))   # no log yet
        self.log.write_text('[pipeline-archive] 6144 / 29300 pipelines checked or built\n')
        self.assertEqual(self.steps.count('compute-pipelines'), (6144, 29300))
        with self.log.open('a') as f:   # the tool's other lines: more than the 4 KB the Launcher reads each second
            f.write('[par] pipeline written to its archive\n' * 400)
        self.assertEqual(self.steps.count('compute-pipelines'), (6144, 29300))
        with self.log.open('a') as f:
            f.write('[pipeline-archive] 6656 / 29300 pipelines checked or built\n')
        self.assertEqual(self.steps.count('compute-pipelines'), (6656, 29300))

    def test_a_counter_is_its_own_steps(self):
        self.log.write_text('prepared 5/9\n')
        self.steps.count('compute-pipelines')
        (self.logs / 'next.log').write_text('no counter here\n')
        self.assertIsNone(self.steps.count('next'))


class StayAwake(unittest.TestCase):
    def test_caffeinate_waits_for_the_build_and_its_absence_is_no_error(self):
        with mock.patch.object(build_job.subprocess, 'Popen') as popen:
            build_job.stay_awake(4242)
        self.assertEqual(popen.call_args.args[0], ['/usr/bin/caffeinate', '-i', '-w', '4242'])
        with mock.patch.object(build_job.subprocess, 'Popen', side_effect=FileNotFoundError):
            build_job.stay_awake(4242)


class History(unittest.TestCase):
    def test_measured_fraction_and_skipped_steps(self):
        e = history.Estimator([('a', 10.0), ('b', 30.0), ('c', 60.0)])
        self.assertEqual(e.update('a', 5, 1)[:2], (0.05, 95.0))
        self.assertEqual(e.update('c', 0, 3)[:2], (0.4, 60.0))   # b skipped (inputs unchanged): counted as done
        self.assertEqual(e.update('c', 600, 3)[0], 0.99)         # never 1 before the build ends
        self.assertEqual(e.update('zzz', 1, 3), (0.99, None, True, None))

    def test_without_a_record_the_stage(self):
        e = history.Estimator(None)
        self.assertEqual(e.update('x', 5, 3), (history.STAGE_STARTS[3], None, False, None))

    def test_record_and_load(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'r.json'
            history.record(path, [('a', 100.0), ('b', 110.0)], 150.0)
            self.assertEqual(history.load(path), [('a', 10.0), ('b', 40.0)])
            path.write_text('{damaged')
            self.assertIsNone(history.load(path))


class Checks(unittest.TestCase):
    def test_no_homebrew_package_is_needed(self):
        source = repo.BUILD_APP.read_text()
        start = source.index('def developer_tools(')   # the checks of a build that compiles (prerequisites calls it)
        body = source[start:source.index('\n\n\n', start)]   # the function alone, not the comment after it
        self.assertNotIn('libvpx', body)          # built from pinned sources (codec_libraries), not checked in Homebrew
        self.assertIn("codec_libraries(getattr(args, 'platform', 'macos'))", body)
        # Ocarina of Time links dav1d statically from that build and needs no llvm or ffmpeg (2026-11-12), so the window
        # asks for nothing from Homebrew: a Homebrew path back in its build has to come with a check here.
        oot = (repo.REPO / 'games/oot/Makefile').read_text() + (repo.REPO / 'games/oot/build.py').read_text()
        for gone in ('opt/dav1d', 'libdav1d.dylib', 'llvm@23', 'llvm-objcopy', 'ffmpeg'):
            self.assertNotIn(gone, oot)

    def test_every_check_has_text(self):
        for c in checks.checks(tempfile.gettempdir()):
            self.assertTrue(c['text'])
            self.assertTrue(c['ok'] or c['fix'], c['id'])


FAKE_BUILD = textwrap.dedent('''
    import sys, time, pathlib
    args = sys.argv[1:]
    work = pathlib.Path(args[args.index('--work') + 1])
    (work / 'logs').mkdir(parents=True, exist_ok=True)
    def say(m): print(f'[{time.strftime("%H:%M:%S")}] {m}', flush=True)
    say('1/4 code: rewriting main')
    (work / 'logs/rewrite-main.log').write_text('x')
    time.sleep(1.2)
    say('3/4 shaders: translating')
    (work / 'logs/prepare-shader-seed.log').write_text('prepared 100/400, skipped 0; 1.0s\\nprepared 300/400, skipped 0; 2.0s\\n')
    time.sleep(1.5)
    mode = (work / 'mode').read_text() if (work / 'mode').exists() else 'ok'
    if mode == 'fail':
        print('\\nERROR: tool failed (exit 3); full output: ' + str(work / 'logs/prepare-shader-seed.log'), file=sys.stderr)
        print('last line of the tool', file=sys.stderr)
        sys.exit(1)
    if mode == 'compute':   # games/oot/build.py's error (the test writes it) naming its log, in a folder with spaces
        log = work / 'The Legend of Zelda/logs/compute-pipelines.log'
        log.parent.mkdir(parents=True)
        log.write_text('[RED] compute shader 2772aad01da8f00d: Compiler encountered XPC_ERROR_CONNECTION_INTERRUPTED\\n')
        print('[RED] 2 listed pipelines were not built; see ' + str(log), flush=True)
        print('\\nERROR: ' + (work / 'message').read_text().replace('LOG', str(log)), file=sys.stderr)
        sys.exit(1)
    if mode == 'slow':
        time.sleep(30)
    say('done in 0 min: ' + args[args.index('-o') + 1])
''')


class Run(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.script = self.dir / 'build_app.py'
        self.script.write_text(FAKE_BUILD)
        self.logs = mock.patch.object(build_job, 'LOGS', self.dir / 'logs')
        self.logs.start()
        self.request = dict(plan=dict(game='dkb', base=str(self.dir), blocks=[]), output_dir=str(self.dir / 'out'),
                            work_root=str(self.dir / 'work'))

    def tearDown(self):
        self.logs.stop()
        self.tmp.cleanup()

    script_of_its_own = True   # else the job is a real one, its command patched by the test

    def events(self, mode='ok'):
        (self.dir / 'work/dkb').mkdir(parents=True, exist_ok=True)
        (self.dir / 'work/dkb/mode').write_text(mode)
        out = io.StringIO()
        code = build_job.run(self.request, Emitter(out), self.dir / 'history', script=self.script if self.script_of_its_own else None)
        return code, [json.loads(line) for line in out.getvalue().splitlines()]

    def test_a_build_reports_stages_steps_progress_and_records_its_times(self):
        code, events = self.events()
        kinds = [e['event'] for e in events]
        self.assertEqual(code, 0)
        self.assertEqual(kinds[0], 'plan')
        self.assertEqual([e['index'] for e in events if e['event'] == 'stage'], [1, 3])
        self.assertEqual([e['name'] for e in events if e['event'] == 'step'], ['rewrite-main', 'prepare-shader-seed'])
        self.assertIn('progress', kinds)
        self.assertIn((300, 400), [(e.get('step_done'), e.get('step_total')) for e in events if e['event'] == 'progress'])
        self.assertEqual(events[-1]['event'], 'done')
        self.assertTrue(events[-1]['ok'])
        steps = history.load(history.record_path(self.dir / 'history', 'dkb', 'macos'))
        self.assertEqual([n for n, _ in steps], ['rewrite-main', 'prepare-shader-seed'])
        _, again = self.events()   # the second build's bar comes from the first one's times
        self.assertTrue(again[0]['measured'])
        self.assertTrue(any(e['event'] == 'progress' and e['left'] is not None for e in again))

    def test_a_build_that_worked_takes_the_contributions_along_and_tidies_the_codes(self):
        """What only a real build does (run without a script of the test's own): the app goes into the list, its
        contribution file comes out of the replaced app's code, and the codes nothing needs go (old_sources.py)."""
        old, new, out = self.dir / 'code/shader-list-contribution', self.dir / 'stays', self.dir / 'Zelda.app'
        old.mkdir(parents=True)
        (old / '.shader-list-contribution.txt.upload').write_text('off\n')
        for mode, asked in (('fail', 0), ('ok', 1)):
            with self.subTest(mode), mock.patch.object(installed, 'remember') as remember, mock.patch.object(old_sources, 'start') as start, \
                    mock.patch.object(old_sources, 'contributions', side_effect=[old, new]), \
                    mock.patch('tools.builder_jobs.build_errors.report', return_value=None), \
                    mock.patch.multiple(build_job, check_folders=mock.DEFAULT, check_memory=mock.DEFAULT, command=lambda request, python: (
                        self.script, ['--work', str(self.dir / 'work/dkb'), '-o', str(out)], self.dir / 'work/dkb', out, 'shaders', 'totk')):
                self.script_of_its_own = False
                code, events = self.events(mode)
                self.assertEqual((code == 0, events[-1]['ok']), (mode == 'ok', mode == 'ok'))
                self.assertEqual((remember.call_count, start.call_count), (asked, asked))
                self.assertEqual((new / '.shader-list-contribution.txt.upload').is_file(), mode == 'ok')
        remember.assert_called_with([str(out)])

    def test_a_failure_names_the_error_and_the_step_log(self):
        code, events = self.events('fail')
        done = events[-1]
        self.assertNotEqual(code, 0)
        self.assertFalse(done['ok'])
        self.assertTrue(done['message'].startswith('tool failed (exit 3)'))
        self.assertIn('last line of the tool', done['detail'])
        self.assertTrue(done['step_log'].endswith('prepare-shader-seed.log'))
        self.assertTrue(Path(done['log']).is_file())

    def test_the_log_starts_with_the_disks_of_its_folders(self):
        """A failed build's report sends this log whole: its first line says what kind of disk the work folder and the
        app's folder are on, and the space free there (tools/folder_check.py disks; the site's reports 83 and 85 of
        2026-12-14 gave only the free space of an external disk that a write into the work folder failed on)."""
        _, events = self.events('fail')
        first = Path(events[-1]['log']).read_text().splitlines()[0]
        self.assertRegex(first, r'^\[launcher\] disks: work folder \w+, \d+ GB free; app folder \w+, \d+ GB free$')

    def test_a_failure_naming_its_log_otherwise_names_it_too(self):
        """Ocarina of Time's "the reason is in <log>" (games/oot/build.py missing_compute_message) names the log its error
        report carries, as build_app.py's "full output: <log>" does: the site's report 114 of 2026-12-14 (an M5 whose
        Metal compiler failed on two compute pipelines) came with the Launcher's log alone."""
        spec = importlib.util.spec_from_file_location('oot_build_message', ROOT / 'games/oot/build.py')
        oot = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(oot)
        keys = ['2772aad01da8' + 'f' * 52 + '-b7530f698e76_b', '265296965a53' + 'e' * 52 + '-b7530f698e76_b']
        (self.dir / 'work/dkb').mkdir(parents=True)
        (self.dir / 'work/dkb/message').write_text(oot.missing_compute_message(keys, 'applegpu_g17g', Path('LOG')))
        code, events = self.events('compute')
        done = events[-1]
        self.assertNotEqual(code, 0)
        self.assertTrue(done['message'].startswith('2 compute pipelines could not be built on this Mac'), done['message'])
        self.assertEqual(done['step_log'], str(self.dir / 'work/dkb/The Legend of Zelda/logs/compute-pipelines.log'))
        for line, log in (('ERROR: x failed (exit 1); full output: /w/logs/a b.log', '/w/logs/a b.log'),
                          ('ERROR: x (full output: /w/logs/x.log)', '/w/logs/x.log'),
                          ('ERROR: could not read the game file (see /w/logs/read.log)', '/w/logs/read.log'),
                          ('ERROR: the reason is in /w/my.logs/c.log. Please report', '/w/my.logs/c.log')):
            self.assertEqual(build_job._FULL_OUTPUT.search(line).group(1), log)
        self.assertIsNone(build_job._FULL_OUTPUT.search('ERROR: see the log above'))

    def test_a_cancel_stops_the_build_group(self):
        (self.dir / 'work/dkb').mkdir(parents=True)
        (self.dir / 'work/dkb/mode').write_text('slow')
        request = self.dir / 'request.json'
        request.write_text(json.dumps(self.request))
        runner = textwrap.dedent(f'''
            import sys; sys.path.insert(0, {str(ROOT)!r})
            from unittest import mock; from pathlib import Path
            from tools.builder_jobs import build_job
            from tools.builder_jobs.events import Emitter
            import json
            build_job.LOGS = Path({str(self.dir / 'logs')!r})
            sys.exit(build_job.run(json.loads(Path({str(request)!r}).read_text()), Emitter(sys.stdout),
                                   Path({str(self.dir / 'history')!r}), script=Path({str(self.script)!r})))
        ''')
        p = subprocess.Popen([sys.executable, '-c', runner], stdout=subprocess.PIPE, text=True)
        lines = []
        for line in p.stdout:
            lines.append(json.loads(line))
            if lines[-1]['event'] == 'step' and lines[-1]['name'] == 'prepare-shader-seed':
                p.send_signal(signal.SIGINT)
        p.wait(timeout=20)
        self.assertIn('cancelling', [e['event'] for e in lines])
        self.assertFalse(lines[-1]['ok'])
        self.assertTrue(lines[-1]['cancelled'])

    def test_a_killed_job_takes_its_build_along_and_keeps_the_lock_until_then(self):
        """Report 2334: the job ended without its cancel, its build went on alone and the next one wrote into the same
        work folder. The build here ignores SIGINT for a second, so the lock is seen held after the job is gone."""
        (self.dir / 'work/dkb').mkdir(parents=True)
        request, pid_file, home = self.dir / 'request.json', self.dir / 'build.pid', self.dir / 'home'
        request.write_text(json.dumps(self.request))
        script = self.dir / 'stubborn.py'
        script.write_text(textwrap.dedent(f'''
            import os, signal, sys, time
            from pathlib import Path
            def late(*_):
                time.sleep(1); sys.exit(1)
            signal.signal(signal.SIGINT, late)
            Path({str(pid_file)!r}).write_text(str(os.getpid()))
            print("1/4 working", flush=True)
            time.sleep(60)
        '''))
        runner = textwrap.dedent(f'''
            import json, sys; sys.path.insert(0, {str(ROOT)!r})
            from pathlib import Path
            from tools.builder_jobs import build_job, shared
            from tools.builder_jobs.events import Emitter
            build_job.LOGS = Path({str(self.dir / 'logs')!r})
            with shared.claim(sys.stdout, "test", {str(home)!r}) as (tee, record):
                build_job.run(json.loads(Path({str(request)!r}).read_text()), Emitter(tee), Path({str(self.dir / 'history')!r}),
                              script=Path({str(script)!r}), record=record, lock=tee.lock)
        ''')
        p = subprocess.Popen([sys.executable, '-c', runner], stdout=subprocess.DEVNULL)
        self.addCleanup(p.wait)
        self.addCleanup(p.kill)
        until = time.time() + 20
        while time.time() < until and not (pid_file.exists() and pid_file.read_text()):
            time.sleep(0.05)
        build = int(pid_file.read_text())
        time.sleep(0.3)
        p.kill()
        p.wait()

        def running():
            try:
                os.kill(build, 0)
                return True
            except ProcessLookupError:
                return False
        with self.assertRaises(shared.Busy):
            with shared.claim(io.StringIO(), 'the next one', home):
                pass
        self.assertTrue(running())   # the lock was held because its build still ran
        until = time.time() + 15
        while time.time() < until and running():
            time.sleep(0.05)
        self.assertFalse(running(), 'the build went on without its job')
        while time.time() < until:
            try:
                with shared.claim(io.StringIO(), 'the next one', home):
                    return
            except shared.Busy:
                time.sleep(0.1)
        self.fail('the lock was not given back')


if __name__ == '__main__':
    unittest.main()
