"""tools/port_app: what the build.py and packagers of Super Mario Odyssey, Animal Crossing and Echoes of Wisdom share
(2026-11-18). The adapter keeps MNG Launcher's command line and the express update's entry; the bundle steps sign
and record as build_app.py does for the Zelda games. Everything runs in temporary folders."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from answering_app import answering  # noqa: E402
from tools import first_start  # noqa: E402
from tools.port_app import adapter, bundle  # noqa: E402

GAMES = ('odyssey', 'acnh', 'eow', 'mk8dx')


def load_build(game):
    sys.path.insert(0, str(ROOT / f'games/{game}'))
    spec = importlib.util.spec_from_file_location(f'port_app_test_{game}', ROOT / f'games/{game}/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def png(path, size=16):
    """A small opaque PNG, for the icon conversion."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
    rows = b''.join(b'\0' + b'\x20\x80\xe0' * size for _ in range(size))
    Path(path).write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


class Temp(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name).resolve()


class Adapter(Temp):
    def test_stage_lines_are_what_the_launcher_reads(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            adapter.stage(5, 8, 'Loader tables')
        self.assertEqual(out.getvalue(), '5/8 Loader tables\n')

    def test_the_work_folder_is_outside_the_checkout_and_the_app(self):
        app = self.root / 'A.app'
        for bad in (ROOT, ROOT / 'build', ROOT.parent, app, app / 'Contents/work'):
            with self.assertRaisesRegex(ValueError, 'outside the checkout'):
                adapter.checked_work(bad, app, ROOT)
        self.assertEqual(adapter.checked_work(self.root / 'work', app, ROOT), self.root / 'work')

    def test_python_for_keeps_a_venv_whose_marker_matches(self):
        for kind in ('packages', 'requirements'):
            work = self.root / kind
            (work / 'venv/bin').mkdir(parents=True)
            (work / 'venv/bin/python').write_text('')
            requirements = self.root / 'requirements.txt'
            requirements.write_text('lz4==4.4.5\n')
            if kind == 'packages':
                (work / 'venv/.packages').write_text('a==1\nb==2\n')
                given = {'packages': ('a==1', 'b==2')}
            else:
                import hashlib
                (work / 'venv/.requirements.sha256').write_text(hashlib.sha256(requirements.read_bytes()).hexdigest() + '\n')
                given = {'requirements': requirements}
            with mock.patch.object(subprocess, 'run', side_effect=AssertionError('no venv should be made')):
                self.assertEqual(adapter.python_for(work, **given), work / 'venv/bin/python')
        with self.assertRaises(TypeError):
            adapter.python_for(self.root)

    def test_python_for_makes_the_venv_again_when_the_pins_change(self):
        work = self.root / 'work'
        (work / 'venv/bin').mkdir(parents=True)
        (work / 'venv/bin/python').write_text('')
        (work / 'venv/.packages').write_text('a==1\n')
        calls = []
        with mock.patch.object(subprocess, 'run', side_effect=lambda cmd, **kw: calls.append(cmd)):
            adapter.python_for(work, packages=('a==2',))
        self.assertEqual(calls[0][1:], ['-m', 'venv', str(work / 'venv')])
        self.assertEqual(calls[1][-1], 'a==2')
        self.assertEqual((work / 'venv/.packages').read_text(), 'a==2\n')

    def test_main_runs_the_update_entry_or_the_build_and_says_errors(self):
        seen = []
        self.assertEqual(adapter.main(lambda argv: seen.append(('build', argv)), lambda a, w: seen.append(('update', a, w)),
                                      ['--update-app', '/A.app', '/w']), 0)
        self.assertEqual(adapter.main(lambda argv: seen.append(('build', argv)), None, ['g.xci', '-k', 'k']), 0)
        self.assertEqual(seen, [('update', Path('/A.app'), Path('/w')), ('build', ['g.xci', '-k', 'k'])])
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            def refuse(argv):
                raise ValueError('no keys')
            self.assertEqual(adapter.main(refuse, None, []), 1)
        self.assertEqual(err.getvalue(), 'ERROR: no keys\n')

    def test_update_reruns_build_py_in_the_work_folder_python(self):
        app, work = self.root / 'A.app', self.root / 'work'
        runs = []
        with mock.patch.object(subprocess, 'run', side_effect=lambda cmd, **kw: runs.append(cmd) or mock.Mock(returncode=0)):
            got = adapter.update_in_venv('/repo/games/x/build.py', app, work, blocker=lambda a, w: '',
                                         python=lambda w: w / 'venv/bin/python')
        self.assertIsNone(got)
        self.assertEqual(runs, [[str(work / 'venv/bin/python'), '/repo/games/x/build.py', '--update-app', str(app), str(work)]])
        with self.assertRaisesRegex(ValueError, 'full build'):
            adapter.update_in_venv('/b.py', app, work, blocker=lambda a, w: 'a full build is required', python=None)
        with mock.patch.object(adapter, 'in_venv', return_value=True):
            self.assertEqual(adapter.update_in_venv('/b.py', app, work, blocker=lambda a, w: '', python=lambda w: 'py'),
                             (app, work, 'py'))

    def test_a_failed_rerun_stops_with_its_words(self):
        with mock.patch.object(subprocess, 'run', return_value=mock.Mock(returncode=1)):
            with self.assertRaisesRegex(ValueError, 'its message above'):
                adapter.reexec('/b.py', 'py', [], stopped='the build stopped (its message above says why)')
            with self.assertRaisesRegex(ValueError, 'ERROR line'):
                adapter.reexec('/b.py', 'py', [])

    def test_the_build_reruns_with_the_work_folder_and_app_named(self):
        runs = []
        with mock.patch.object(subprocess, 'run', side_effect=lambda cmd, **kw: runs.append(cmd) or mock.Mock(returncode=0)):
            self.assertTrue(adapter.rerun_in_venv('/b.py', 'py', self.root / 'w', ['g.xci', '-k', 'k'], self.root / 'A.app'))
        self.assertEqual(runs[0], ['py', '/b.py', 'g.xci', '-k', 'k', '--work', str(self.root / 'w'), '-o', str(self.root / 'A.app')])

    def test_inputs_and_output(self):
        game, keys = self.root / 'g.xci', self.root / 'prod.keys'
        game.write_text(''), keys.write_text('')
        p = adapter.parser('doc')
        adapter.add_inputs(p, game_help='', update_help='', update_required=False)
        adapter.add_fonts(p)
        adapter.add_output(p, 'Some Game', 'some')
        args = p.parse_args([str(game), '-k', str(keys), '--work', str(self.root / 'w')])
        self.assertEqual(adapter.inputs(args), (game, keys, None))
        with contextlib.redirect_stdout(io.StringIO()) as said:
            out, work = adapter.output_and_work(args, game, 'Some Game', 'some')
        self.assertEqual((out, work), (self.root / 'Some Game.app', self.root / 'w'))
        self.assertTrue(work.is_dir())
        self.assertIn('given with --work', said.getvalue())
        with self.assertRaisesRegex(ValueError, 'must end in .app'):
            adapter.output_and_work(p.parse_args([str(game), '-k', str(keys), '-o', str(self.root / 'x')]), game, 'G', 'g')
        with self.assertRaisesRegex(ValueError, 'no such file'):
            adapter.inputs(p.parse_args([str(game), '-k', str(keys), '--update', str(self.root / 'missing.nsp')]))

    def test_fonts_ready_and_first_missing(self):
        fonts = self.root / 'fonts'
        fonts.mkdir()
        rows = [{'type': i, 'name': f'n{i}'} for i in range(6)]
        for row in rows:
            (fonts / f'{row["type"]}-{row["name"]}.bfttf').write_bytes(b'x')
        (fonts / 'manifest.json').write_text(json.dumps({'status': 'pass', 'fonts': rows}))
        self.assertTrue(adapter.fonts_ready(fonts))
        self.assertFalse(adapter.fonts_ready(fonts, ('bfttf_bytes',)))
        self.assertFalse(adapter.fonts_ready(self.root))
        self.assertEqual(adapter.first_missing([(fonts / 'manifest.json', 'x')]), '')
        self.assertEqual(adapter.first_missing([(fonts / 'nope', 'build Python')]),
                         'the work folder has no build Python: a full build is required')


class Update(Temp):
    """The parts every port's express update shares: the full build's own steps, with None for each game file."""
    BUNDLE_ID = 'org.macnativegames.game'

    def setUp(self):
        super().setUp()
        self.app, self.work = self.root / 'apps/Game.app', self.root / 'work'
        self.work.mkdir()

    def install(self, version='1.0.1', bundle_id=BUNDLE_ID):
        (self.app / 'Contents').mkdir(parents=True, exist_ok=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': bundle_id, 'CFBundleShortVersionString': version}))

    def put(self, *names):
        for name in names:
            (self.work / name).parent.mkdir(parents=True, exist_ok=True)
            (self.work / name).write_text('there')

    def test_without_a_game_file_any_finished_step_counts(self):
        """Its result is still checked against the game's pins, by the step itself."""
        game = self.root / 'game.nsp'
        game.write_bytes(b'12345')
        record = {'source': str(game), 'source_size': 5}
        self.assertTrue(adapter.same_source(record, game))
        self.assertTrue(adapter.same_source(record, None))
        self.assertFalse(adapter.same_source({**record, 'source_size': 4}, game))
        self.assertFalse(adapter.same_source({**record, 'source': '/other.nsp'}, game))
        for unfinished in (None, {}):
            self.assertFalse(adapter.same_source(unfinished, None))
            self.assertFalse(adapter.same_source(unfinished, game))

    def test_the_installed_app_says_what_it_is(self):
        self.assertIsNone(adapter.app_info(self.app))
        self.assertEqual(adapter.app_version(self.app), '')
        self.install()
        self.assertEqual(adapter.app_info(self.app)['CFBundleIdentifier'], self.BUNDLE_ID)
        self.assertEqual(adapter.app_version(self.app), '1.0.1')
        (self.app / 'Contents/Info.plist').write_bytes(b'not a property list')
        self.assertIsNone(adapter.app_info(self.app))
        self.assertEqual(adapter.app_version(self.app), '')

    def test_the_blocker_names_what_is_missing(self):
        needed = [(self.work / 'code', 'code'), (self.work / 'romfs.bin', 'RomFS')]

        def blocker():
            return adapter.app_blocker(self.app, 'Game', self.BUNDLE_ID, needed)
        self.assertEqual(blocker(), 'the app has no readable Info.plist: a full build is required')
        self.install(bundle_id='org.example.other')
        self.assertEqual(blocker(), 'not a Game app MNG Launcher built: a full build is required')
        self.install()
        self.put('code')
        self.assertEqual(blocker(), 'the work folder has no RomFS: a full build is required')
        self.put('romfs.bin')
        self.assertEqual(blocker(), '')

    def test_what_an_extraction_leaves(self):
        def names(**options):
            return {str(path.relative_to(self.work)): what
                    for path, what in adapter.extracted_files(self.work, 'v101', '1.0.1', ('main', 'subsdk0'), **options)}
        code = {'extracted/v101/exefs/main': '1.0.1 code', 'extracted/v101/exefs/subsdk0': '1.0.1 code'}
        record = {'extracted/v101/extraction-manifest.json': '1.0.1 code'}
        romfs = {'extracted/v101/romfs/index.json': '1.0.1 RomFS', 'extracted/v101/romfs/romfs.bin': '1.0.1 RomFS'}
        fonts = {'extracted/firmware/shared-fonts/manifest.json': 'system fonts'}
        self.assertEqual(names(), {**code, **record, **romfs, **fonts})
        self.assertEqual(names(manifest=False), {**code, **romfs, **fonts})
        self.assertEqual(names(fonts=False), {**code, **record, **romfs})

    def test_an_update_keeps_to_the_version_of_the_app(self):
        """The work folder may hold several: the one the installed app says it is decides, never the newest."""
        asked = []

        def needed(folder, shown):
            asked.append((folder, shown))
            return [(self.work / folder / 'code', f'{shown} code')]

        def blocker():
            return adapter.version_blocker(self.app, 'Game', self.BUNDLE_ID, {'1.0.0': 'v0', '1.0.1': 'v65536'}, needed)
        self.assertIn('no readable Info.plist', blocker())
        self.install('1.0.1')
        self.put('v0/code')
        self.assertEqual(blocker(), 'the work folder has no 1.0.1 code: a full build is required')
        self.install('1.0.0')
        self.assertEqual(blocker(), '')
        self.assertEqual(asked, [('v65536', '1.0.1'), ('v0', '1.0.0')])
        self.install('2.0')
        self.assertEqual(blocker(), 'this port runs 1.0.0 and 1.0.1, the app is 2.0: a full build is required')
        self.install('')
        self.assertIn('the app is of no version: a full build is required', blocker())
        self.install('2.0', bundle_id='org.example.other')
        self.assertIn('not a Game app', blocker())

    def test_a_step_without_its_game_file_stops_in_the_caller_s_class(self):
        class Refused(ValueError):
            pass
        self.assertIsNone(adapter.need_game(self.root / 'game.nsp', 'RomFS'))
        with self.assertRaisesRegex(ValueError, '^the work folder has no verified RomFS: a full build is required$'):
            adapter.need_game(None, 'RomFS')
        with self.assertRaises(Refused):
            adapter.need_game(None, 'RomFS', Refused)

    def script_args(self, *argv, **options):
        p = adapter.parser('a script')
        for name in ('--game', '--shared-fonts', '--work', '--out', '--app'):
            p.add_argument(name, type=Path)
        said = io.StringIO()
        with contextlib.redirect_stderr(said):
            try:
                return adapter.script_args(p, list(argv), ('game', 'shared-fonts'), **options)
            except SystemExit as stopped:
                self.assertEqual(stopped.code, 2)
                return said.getvalue().strip().splitlines()[-1].split('error: ')[1]

    def test_a_script_takes_its_game_files_or_from_work(self):
        built = self.script_args('--game', 'g', '--shared-fonts', 'f')
        self.assertEqual((built.game, built.shared_fonts, built.from_work), (Path('g'), Path('f'), None))
        updated = self.script_args('--from-work', '1.0.1', '--work', 'w', '--out', 'o')
        self.assertEqual((updated.from_work, updated.work, updated.game, updated.shared_fonts), ('1.0.1', Path('w'), None, None))
        self.assertEqual(self.script_args('--game', 'g'), 'the following arguments are required: --shared-fonts')
        self.assertEqual(self.script_args('--from-work', '1.0.1', '--work', 'w'), 'the following arguments are required: --out')
        for given in ('--game', '--shared-fonts'):
            self.assertEqual(self.script_args('--from-work', '1.0.1', '--work', 'w', '--out', 'o', given, 'x'),
                             '--from-work takes no game files')
        self.assertEqual(self.script_args('--from-work', '1.0.1', '--work', 'w', update_needs=('work', 'app')),
                         'the following arguments are required: --app')

    def test_the_version_from_work_names(self):
        class Refused(ValueError):
            pass
        versions = {'v0': {'display_version': '1.0.0'}, 'v65536': {'display_version': '1.0.1'}}
        self.assertEqual(adapter.version_folder(versions, '1.0.1'), 'v65536')
        with self.assertRaisesRegex(Refused, '^2.0 is not a version this port runs$'):
            adapter.version_folder(versions, '2.0', Refused)

    def script(self, body):
        path = self.root / 'build_game.py'
        path.write_text('import json, sys\nfrom pathlib import Path\n' + body)
        return path

    def test_an_update_runs_the_script_for_the_version_of_the_app(self):
        """The script's own steps, told the version, the work folder and the app, and no game file."""
        script = self.script('Path(sys.argv[4]).joinpath("argv.json").write_text(json.dumps(sys.argv[1:]))\n'
                             'print("[04:05:06] 2. data: kept")\nprint("a line of its own")\n')
        self.install()
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            done = adapter.from_work(script, self.app, self.work, blocker=lambda app, work: '', total=5, names={2: 'data'})
        self.assertEqual(done, self.app)
        self.assertEqual(json.loads((self.work / 'argv.json').read_text()),
                         ['--from-work', '1.0.1', '--work', str(self.work), '--out', str(self.app)])
        self.assertEqual(said.getvalue().splitlines(), ['[04:05:06] 2/5 data: kept', 'a line of its own', f'Built: {self.app}'])

    def test_a_blocked_update_never_starts_the_script(self):
        script = self.script('Path(sys.argv[4]).joinpath("started").write_text("")\n')
        self.install()
        with self.assertRaisesRegex(ValueError, '^the work folder has no RomFS: a full build is required$'):
            adapter.from_work(script, self.app, self.work, total=5, names={},
                              blocker=lambda app, work: 'the work folder has no RomFS: a full build is required')
        self.assertFalse((self.work / 'started').exists())

    def test_the_script_s_error_is_the_update_s(self):
        script = self.script('print("ERROR: the work folder has no verified RomFS: a full build is required", file=sys.stderr)\n'
                             'sys.exit(1)\n')
        self.install()
        said = io.StringIO()
        with contextlib.redirect_stdout(said), self.assertRaisesRegex(
                ValueError, '^build_game.py stopped: the work folder has no verified RomFS: a full build is required$'):
            adapter.from_work(script, self.app, self.work, blocker=lambda app, work: '', total=5, names={})
        self.assertEqual(said.getvalue(), '')

    def test_steps_before_the_script_s_own_are_counted(self):
        script = self.script('print("1. code: rewritten")\nprint("5. more than there are")\n')
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            adapter.relay([sys.executable, script], total=6, names={}, first=2)
        lines = [re.sub(r'^\[[0-9:]{8}\] ', '', line) for line in said.getvalue().splitlines()]
        self.assertEqual(lines, ['3/6 code: rewritten', '5. more than there are'])


class GameAdapters(Temp):
    """Each game's build.py keeps MNG Launcher's command line, its constants and the update's entry."""

    def test_help_lists_the_launcher_options(self):
        for game in GAMES:
            done = subprocess.run([sys.executable, str(ROOT / f'games/{game}/build.py'), '--help'],
                                  capture_output=True, text=True, cwd=self.root)
            self.assertEqual(done.returncode, 0, done.stderr)
            for option in ('-k KEYS', '--update UPDATE', '--firmware FIRMWARE', '--shared-fonts SHARED_FONTS',
                           '--work WORK', '-o OUT', f'MacNativeGames-work/{game}'):
                self.assertIn(option, done.stdout, (game, option))
        acnh = subprocess.run([sys.executable, str(ROOT / 'games/acnh/build.py'), '--help'], capture_output=True, text=True).stdout
        for option in ('--dlc DLC', '--fps-mod FPS_MOD', '--no-fps-mod'):
            self.assertIn(option, acnh)

    def test_the_launchers_argv_is_accepted_and_the_work_folder_checked(self):
        game, keys, update = self.root / 'g.xci', self.root / 'prod.keys', self.root / 'u.nsp'
        for path in (game, keys, update):
            path.write_text('')
        for name in GAMES:
            build = load_build(name)
            argv = [str(game), '-k', str(keys), '--update', str(update), '--work', str(ROOT / 'inside'), '-o', str(self.root / 'X.app')]
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as err:
                self.assertEqual(build.main(argv), 1)
            self.assertIn('ERROR: the work folder must be outside the checkout', err.getvalue(), name)

    def test_update_app_refuses_another_app_with_an_error_line(self):
        app = self.root / 'Other.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.example.other'}))
        for name in GAMES:
            build = load_build(name)
            with contextlib.redirect_stderr(io.StringIO()) as err:
                self.assertEqual(build.main(['--update-app', str(app), str(self.root / 'work')]), 1)
            self.assertTrue(err.getvalue().startswith('ERROR: '), (name, err.getvalue()))
            self.assertTrue(build.blocker(app, self.root / 'work'))

    def test_identity(self):
        names = {'odyssey': ('Super Mario Odyssey', 'org.macnativegames.odyssey'),
                 'acnh': ('Animal Crossing New Horizons', 'org.macnativegames.acnh'),
                 'eow': ('The Legend of Zelda Echoes of Wisdom', 'org.macnativegames.eow'),
                 'mk8dx': ('Mario Kart 8 Deluxe', 'org.macnativegames.mk8dx')}
        for name, (app, bundle_id) in names.items():
            build = load_build(name)
            self.assertEqual((build.APP_NAME, build.BUNDLE_ID), (app, bundle_id))
            self.assertTrue(callable(build.blocker) and callable(build.update) and callable(build.main))


class Bundle(Temp):
    def test_info_keys(self):
        info = bundle.bundle_info(executable='E', bundle_id='org.example.e', name='N', display_name='D', version='1.0',
                                  build='1', minimum_system='26.0', icon_file='AppIcon')
        self.assertEqual(sorted(info), ['CFBundleDevelopmentRegion', 'CFBundleDisplayName', 'CFBundleExecutable',
                                        'CFBundleIconFile', 'CFBundleIdentifier', 'CFBundleInfoDictionaryVersion',
                                        'CFBundleName', 'CFBundlePackageType', 'CFBundleShortVersionString',
                                        'CFBundleVersion', 'LSApplicationCategoryType', 'LSMinimumSystemVersion',
                                        'NSHighResolutionCapable'])
        self.assertNotIn('CFBundleIconFile', bundle.bundle_info(executable='E', bundle_id='i', name='N', display_name='D',
                                                                version='1', build='1', minimum_system='26.0'))

    def test_update_record_has_build_app_keys(self):
        import build_app
        info = {}
        build_app.record_update_source(info, self.root / 'work')
        self.assertEqual(bundle.update_record((self.root / 'work').resolve(), build_app.REPO), info)
        self.assertRegex(info.get('MNGSourceCommit', ''), r'^[0-9a-f]{7}$')

    def test_the_commit_is_build_app_s(self):
        """MNG Launcher builds from its own copy of the source: no .git, the commit in .mng-source-commit. Only git was
        asked, so no port it built named its commit: not in a crash report, and its card's update button stayed blue."""
        import build_app
        self.assertEqual(bundle.source_commit(build_app.REPO), build_app.source_commit())
        self.assertFalse(bundle.source_commit(self.root))
        self.assertNotIn('MNGSourceCommit', bundle.update_record(self.root, self.root))
        (self.root / '.mng-source-commit').write_text('0123abc' + 'd' * 33 + '\n')
        self.assertEqual(bundle.source_commit(self.root), '0123abc')
        self.assertEqual(bundle.update_record(self.root, self.root)['MNGSourceCommit'], '0123abc')
        with mock.patch.object(build_app, 'REPO', self.root):
            self.assertEqual(build_app.source_commit(), '0123abc')

    def test_the_app_records_its_code_s_number(self):
        """User 2026-12-29: "显示 代码的 version，游戏设置页面也是". The number a code update has: of the record the source carries,
        of a checkout its commits; an update never leaves the number of the code before it."""
        import build_app
        from tools import code_number, game_code
        self.assertEqual(code_number.FILE, game_code.FILE)
        here = subprocess.run(['git', '-C', str(build_app.REPO), 'rev-parse', '--is-shallow-repository'], capture_output=True, text=True).stdout.strip()
        if here == 'false':
            self.assertEqual(bundle.update_record(self.root, build_app.REPO)['MNGCodeNumber'], str(game_code.record()['number']))
        self.assertNotIn('MNGCodeNumber', bundle.update_record(self.root, self.root))   # neither a record nor a checkout
        info = {'MNGCodeNumber': '3419'}
        with mock.patch.object(build_app, 'REPO', self.root):
            build_app.record_update_source(info, self.root)
            self.assertNotIn('MNGCodeNumber', info)
            (self.root / game_code.FILE).write_text(json.dumps({'schema': game_code.SCHEMA, 'commit': 'a' * 40, 'number': 3460, 'games': {}}))
            build_app.record_update_source(info, self.root)
        self.assertEqual(info['MNGCodeNumber'], '3460')
        self.assertEqual(bundle.update_record(self.root, self.root)['MNGCodeNumber'], '3460')

    def test_signing_requirement_is_build_app_s(self):
        source = (ROOT / 'build_app.py').read_text()
        sign_app = source[source.index('def sign_app('):]
        self.assertIn("f'-r=designated => identifier \"{bundle_id}\"'", sign_app[:sign_app.index('\ndef ')])
        mine = (ROOT / 'tools/port_app/bundle.py').read_text()
        self.assertIn("f'-r=designated => identifier \"{bundle_id}\"'", mine)

    def test_clones_follow_or_keep_links(self):
        source = self.root / 'src'
        (source / 'sub').mkdir(parents=True)
        (source / 'sub/file').write_text('data')
        os.symlink('sub/file', source / 'link')
        bundle.clone_file(source / 'link', self.root / 'out/followed')
        self.assertFalse((self.root / 'out/followed').is_symlink())
        self.assertEqual((self.root / 'out/followed').read_text(), 'data')
        bundle.clone_tree(source, self.root / 'out/tree')
        self.assertTrue((self.root / 'out/tree/link').is_symlink())
        self.assertEqual((self.root / 'out/tree/sub/file').read_text(), 'data')

    def test_staging_replaces_only_a_complete_app(self):
        out = self.root / 'G.app'
        (out / 'Contents').mkdir(parents=True)
        (out / 'Contents/old').write_text('old')
        folder = out.stat().st_ino
        with self.assertRaises(RuntimeError):
            with bundle.staged(out) as stage:
                (stage / 'Contents').mkdir(parents=True)
                raise RuntimeError('packaging failed')
        self.assertEqual((out / 'Contents/old').read_text(), 'old')
        self.assertFalse(out.with_name('G.app.partial').exists())
        with mock.patch.object(bundle, 'remove_in_background', shutil.rmtree), bundle.staged(out) as stage:
            self.assertEqual(stage.name, 'G.app.partial')
            answering(stage)
            (stage / 'Contents/new').write_text('new')
        self.assertEqual(sorted(p.name for p in (out / 'Contents').iterdir()), ['Info.plist', 'MacOS', 'new'])
        self.assertFalse(stage.exists())
        # the .app folder itself stays: macOS keeps its first look at an app with the folder (build_app.install_app)
        self.assertEqual(out.stat().st_ino, folder)
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['G.app'])

    def test_leftovers_of_an_earlier_packaging_go(self):
        out = self.root / 'G.app'
        (out / 'Contents').mkdir(parents=True)
        for leftover in ('G.app.partial/Contents/x', 'G.app.replaced-1/Contents/y'):
            (self.root / leftover).parent.mkdir(parents=True)
            (self.root / leftover).write_text('left')
        with mock.patch.object(bundle, 'remove_in_background', shutil.rmtree), bundle.staged(out) as stage:
            self.assertFalse((stage / 'Contents/x').exists())
            answering(stage)
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['G.app'])

    def test_a_link_in_place_of_the_app_is_refused(self):
        (self.root / 'real.app/Contents').mkdir(parents=True)
        os.symlink('real.app', self.root / 'G.app')
        with self.assertRaises(ValueError):
            with bundle.staged(self.root / 'G.app'):
                self.fail('the block must not run')
        self.assertTrue((self.root / 'real.app/Contents').is_dir())


@unittest.skipUnless(shutil.which('codesign') and shutil.which('xcrun'), 'needs codesign and the command line tools')
class InstalledApp(Temp):
    """Packaging again keeps the installed app's folder and every file the new app has unchanged (the same entry in both
    apps' seals, the same mode): such a file is not moved, so it keeps its inode and times, and the runtime's RomFS record
    (runtime/romfs.c proof_for: dev, inode, size, mtime, ctime, birth) still matches after an update (Mario Kart 8 Deluxe,
    2026-12-09: the 12 GB image was hashed again for 31 s at the first start after every express update)."""
    GAME = {'game/romfs/romfs.bin': b'R' * 300000, 'game/romfs/index.json': b'{}', 'game/notes.txt': b'one',
            'game/gone.txt': b'gone', 'game/tool': b'T'}

    @classmethod
    def setUpClass(cls):
        cls.programs = tempfile.TemporaryDirectory()
        source = Path(cls.programs.name) / 'hello.c'   # notes the path it was started by; its app may have a file "refuse"
        source.write_text('''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {   // "refuse": the answer of an app that is not complete
    const char *log = getenv("MNG_TEST_STARTED");
    char path[4096], *end;
    if (argc != 2 || strcmp(argv[1], "--check")) return 2;
    FILE *file = log ? fopen(log, "a") : NULL;
    if (file) { fprintf(file, "%s\\n", argv[0]); fclose(file); }
    snprintf(path, sizeof path, "%s", argv[0]);
    if ((end = strstr(path, "/MacOS/"))) strcpy(end, "/Resources/game/refuse");
    if (access(path, F_OK)) return 0;
    fputs("no game data\\n", stderr);
    return 1;
}
''')
        cls.program = Path(cls.programs.name) / 'S'
        bundle.compile_launcher(source, cls.program)

    @classmethod
    def tearDownClass(cls):
        cls.programs.cleanup()

    def setUp(self):
        super().setUp()
        patcher = mock.patch.object(bundle, 'remove_in_background', shutil.rmtree)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.out = self.root / 'G.app'

    def assemble(self, app, files, modes=None):
        (app / 'Contents/MacOS').mkdir(parents=True)
        bundle.clone_file(self.program, app / 'Contents/MacOS/S')
        for rel, data in files.items():
            path = app / 'Contents/Resources' / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            os.chmod(path, (modes or {}).get(rel, 0o644))
        bundle.write_info(app, bundle.bundle_info(executable='S', bundle_id='org.example.s', name='S', display_name='S',
                                                 version='1', build='1', minimum_system='26.0'))
        bundle.sign(app, 'org.example.s', deep=True)

    def install(self, files, modes=None, check=False):
        with bundle.staged(self.out) as stage:
            self.assemble(stage, files, modes)
            if check:
                bundle.verify_signature(stage)

    def identity(self, rel):
        s = os.stat(self.out / 'Contents/Resources' / rel)
        return s.st_ino, s.st_ctime_ns, s.st_birthtime, s.st_mtime_ns

    def sealed(self):
        return subprocess.run(['codesign', '--verify', '--deep', '--strict', str(self.out)], capture_output=True).returncode == 0

    def test_unchanged_files_stay_and_the_rest_is_the_new_app_s(self):
        self.install(self.GAME)
        folder, image, index = self.out.stat().st_ino, self.identity('game/romfs/romfs.bin'), self.identity('game/romfs/index.json')
        tool = self.identity('game/tool')
        time.sleep(0.05)
        new = {**self.GAME, 'game/notes.txt': b'two', 'game/added.txt': b'added'}
        del new['game/gone.txt']
        self.install(new, modes={'game/tool': 0o755})
        self.assertEqual(self.out.stat().st_ino, folder)
        self.assertEqual(self.identity('game/romfs/romfs.bin'), image)
        self.assertEqual(self.identity('game/romfs/index.json'), index)
        game = self.out / 'Contents/Resources/game'
        self.assertEqual((game / 'notes.txt').read_bytes(), b'two')
        self.assertEqual((game / 'added.txt').read_bytes(), b'added')
        self.assertFalse((game / 'gone.txt').exists())
        # the same bytes with another mode are the new app's file: an executable bit is part of what the app needs
        self.assertNotEqual(self.identity('game/tool')[0], tool[0])
        self.assertEqual(os.stat(game / 'tool').st_mode & 0o777, 0o755)
        self.assertTrue(self.sealed())
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['G.app'])

    def test_a_kept_file_changed_since_its_app_was_signed_is_the_new_app_s(self):
        self.install(self.GAME)
        image = self.out / 'Contents/Resources/game/romfs/romfs.bin'
        image.write_bytes(b'X' * 300000)   # the seal of the installed app no longer matches this file
        self.install(self.GAME)
        self.assertEqual(image.read_bytes(), b'R' * 300000)
        self.assertTrue(self.sealed())
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['G.app'])

    def install_with_data(self, image, notes=b'one'):
        """An app whose image is in a bundle signed by itself (Contents/Helpers), as the ports' GameData and ARK's are.
        Returns the image's identity as it was assembled, before the app goes in."""
        with bundle.staged(self.out) as stage:
            data = stage / 'Contents/Helpers/GameData-1.bundle/Contents'
            (data / 'Resources').mkdir(parents=True)
            bundle.write_info(data.parent, {'CFBundleIdentifier': 'org.example.s.data', 'CFBundlePackageType': 'BNDL'})
            (data / 'Resources/romfs.bin').write_bytes(image)
            subprocess.run(['codesign', '--force', '--sign', '-', str(data.parent)], check=True, capture_output=True)   # nested: not the app
            (stage / 'Contents/Resources').mkdir()
            (stage / 'Contents/Resources/notes.txt').write_bytes(notes)
            (stage / 'Contents/MacOS').mkdir()
            bundle.clone_file(self.program, stage / 'Contents/MacOS/S')
            bundle.write_info(stage, bundle.bundle_info(executable='S', bundle_id='org.example.s', name='S', display_name='S',
                                                        version='1', build='1', minimum_system='26.0'))
            bundle.sign(stage, 'org.example.s', deep=False)
            made = os.stat(data / 'Resources/romfs.bin')
            time.sleep(0.05)
        return made.st_ino, made.st_ctime_ns, made.st_birthtime, made.st_mtime_ns

    def test_a_bundle_signed_by_itself_goes_in_whole(self):
        """Its files keep the inode and times they were packed with, which ARK's receipt of its image names (runtime/romfs.c
        packaged_proof_matches). Moved one by one each got a new ctime, and a seed of 90,000 files took as many renames."""
        image = '../Helpers/GameData-1.bundle/Contents/Resources/romfs.bin'
        first = self.install_with_data(b'R' * 300000)
        self.assertEqual(self.identity(image), first)
        second = self.install_with_data(b'N' * 300000)
        self.assertEqual(self.identity(image), second)
        self.assertNotEqual(second[0], first[0])
        self.install_with_data(b'N' * 300000, notes=b'two')   # the same bundle: the installed one stays where it is
        self.assertEqual(self.identity(image), second)
        self.assertEqual((self.out / 'Contents/Resources/notes.txt').read_bytes(), b'two')
        self.assertTrue(self.sealed())

    def test_a_bundle_goes_in_whole_when_nothing_can_be_kept(self):
        self.install_with_data(b'R' * 300000)
        (self.out / 'Contents/Resources/notes.txt').write_bytes(b'xxx')   # its seal no longer matches: every file is the new app's
        self.install_with_data(b'R' * 300000)
        self.assertEqual((self.out / 'Contents/Resources/notes.txt').read_bytes(), b'one')
        (self.out / 'Contents/Resources/notes.txt').write_bytes(b'xxx')
        third = self.install_with_data(b'N' * 300000)
        self.assertEqual(self.identity('../Helpers/GameData-1.bundle/Contents/Resources/romfs.bin'), third)
        self.assertTrue(self.sealed())

    def test_the_packagers_seal_check_runs_once_after_the_install(self):
        self.install(self.GAME)
        checked = []
        real = bundle.seal_valid
        with mock.patch.object(bundle, 'seal_valid', side_effect=lambda app: checked.append(Path(app)) or real(app)):
            self.install({**self.GAME, 'game/notes.txt': b'two'}, check=True)
        self.assertEqual(checked, [self.out])
        with mock.patch.object(bundle, 'seal_valid', return_value=False), self.assertRaises(ValueError) as stopped:
            self.install({**self.GAME, 'game/notes.txt': b'three'}, check=True)
        self.assertIn('it verified when asked again', str(stopped.exception))
        self.assertEqual((self.out / 'Contents/Resources/game/notes.txt').read_bytes(), b'two')

    def test_a_seal_that_does_not_verify_is_refused_in_codesign_s_words(self):
        """The site's report 115 (2026-12-14) said only that a new app's seal did not verify (build_app.seal_problem)."""
        def spoiled(notes):
            with bundle.staged(self.out) as stage:
                answering(stage, bundle_id='org.example.s')
                note = stage / 'Contents/Resources/notes.txt'
                note.parent.mkdir()
                note.write_bytes(b'signed')
                bundle.sign(stage, 'org.example.s', deep=False)
                bundle.verify_signature(stage)   # what a packager asks for
                note.write_bytes(notes)
        words = r"the new app's signature does not verify \(codesign --verify --strict: .*sealed resource.*\); .*unchanged"
        with self.assertRaisesRegex(ValueError, words):
            spoiled(b'changed since')
        self.assertEqual(list(self.root.iterdir()), [])
        self.install(self.GAME)
        before = self.files()
        with self.assertRaisesRegex(ValueError, words):
            spoiled(b'changed since')
        self.assertEqual(self.files(), before)

    def files(self):
        return {str(p.relative_to(self.out)): (os.lstat(p).st_ino, p.read_bytes() if p.is_file() else None)
                for p in sorted(self.out.rglob('*'))}

    def test_an_interrupted_install_puts_the_installed_app_back(self):
        self.install(self.GAME)
        before = self.files()
        with mock.patch.object(bundle, 'seal_valid', side_effect=KeyboardInterrupt), self.assertRaises(KeyboardInterrupt):
            self.install({**self.GAME, 'game/notes.txt': b'two', 'game/added.txt': b'added'})
        self.assertEqual(self.files(), before)
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['G.app'])

    def install_asked(self, files, put=None):
        """An app put in place by staged() (or by put(new app)), its packager asking for nothing. Returns the paths its
        launcher was started by: the ones while the app was still being assembled, and all of them."""
        log = self.root.parent / f'{self.root.name}-started'
        log.unlink(missing_ok=True)
        self.addCleanup(log.unlink, missing_ok=True)
        started = lambda: log.read_text().splitlines() if log.is_file() else []
        early = []
        with mock.patch.dict(os.environ, MNG_TEST_STARTED=str(log)):
            try:
                if put is None:
                    with bundle.staged(self.out) as stage:
                        self.assemble(stage, files)
                        bundle.verify_signature(stage)
                        early = started()
                else:
                    new = self.root / 'work/New.app'
                    shutil.rmtree(new.parent, ignore_errors=True)
                    self.assemble(new, files)
                    early = started()
                    put(new)
            finally:
                self.started = early, started()
        return self.started

    def test_the_launcher_is_asked_in_the_app_folder_macos_knows(self):
        """The first program started in a new app folder makes macOS read the whole app: 103 of the 105 seconds of packing
        Persona 5 Royal (13.7 GB) went there at every update, for a .partial folder that is thrown away (2026-12-23). In
        the installed app's folder, as Tears of the Kingdom's --check is (build_app.py), it takes no time. A new app is
        read there while it is packed: a player opened Mario Kart 8 Deluxe (13 GB) after 121 s of nothing on the screen,
        for only the packagers that asked (eow, p5r, jamboree, mj2013) had it done."""
        here = str(self.out / 'Contents/MacOS/S')
        self.assertEqual(self.install_asked(self.GAME), ([], [here]))   # a new app: once, where it stays
        self.assertEqual(self.install_asked({**self.GAME, 'game/notes.txt': b'two'}), ([], [here]))
        self.assertEqual((self.out / 'Contents/Resources/game/notes.txt').read_bytes(), b'two')
        self.assertTrue(self.sealed())
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['G.app'])

    def test_an_app_whose_launcher_refuses_it_is_not_installed(self):
        refused = {**self.GAME, 'game/refuse': b''}
        with self.assertRaises(ValueError) as stopped:   # the ERROR line of every port (adapter.main)
            self.install_asked(refused)
        self.assertEqual(str(stopped.exception), 'the app does not start: no game data')
        self.assertEqual(self.started[1], [str(self.out / 'Contents/MacOS/S')])
        self.assertEqual(list(self.root.iterdir()), [], 'no app was there, and none is now')
        self.install(self.GAME)
        before = self.files()
        with self.assertRaises(ValueError) as stopped:
            self.install_asked({**refused, 'game/notes.txt': b'two'})
        self.assertEqual(str(stopped.exception), 'the new app does not start (no game data); the previous app was put back')
        self.assertEqual(self.files(), before)
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ['G.app'])

    def test_an_app_made_elsewhere_is_asked_in_its_place_too(self):
        """games/ori/build.py and games/ot0/build.py: the whole app made in the work folder, then install_app."""
        put, here = lambda new: bundle.install_app(new, self.out, check=True), str(self.out / 'Contents/MacOS/S')
        self.assertEqual(self.install_asked(self.GAME, put), ([], [here]))
        self.assertEqual(self.install_asked({**self.GAME, 'game/notes.txt': b'two'}, put), ([], [here]))
        before = self.files()
        with self.assertRaisesRegex(ValueError, 'the new app does not start'):
            self.install_asked({**self.GAME, 'game/refuse': b''}, put)
        self.assertEqual(self.files(), before)

    def test_an_app_that_names_no_launcher_is_not_installed(self):
        for info in ({'CFBundleIdentifier': 'org.example.s'}, None):
            with self.subTest(info=info), self.assertRaisesRegex(ValueError, 'the app does not start: .*Info.plist'):
                with bundle.staged(self.out) as stage:
                    (stage / 'Contents').mkdir(parents=True)
                    if info:
                        bundle.write_info(stage, info)
            self.assertEqual(list(self.root.iterdir()), [])

    @unittest.skipUnless(shutil.which('codesign') and shutil.which('xcrun'), 'needs codesign and the command line tools')
    def test_a_signed_app_names_its_bundle_id_and_verifies(self):
        for deep in (False, True):
            app = self.root / f'S{deep}.app'
            (app / 'Contents/MacOS').mkdir(parents=True)
            source = self.root / 'hello.c'
            source.write_text('#include <stdio.h>\nint main(int c, char **v) { (void)v; return c == 2 ? 0 : 1; }\n')
            bundle.compile_launcher(source, app / 'Contents/MacOS/S')
            png(self.root / 'icon.png')
            self.assertEqual(bundle.icon(self.root / 'icon.png', app / 'Contents/Resources', 'Icon'), 'Icon')
            self.assertTrue((app / 'Contents/Resources/Icon.icns').read_bytes().startswith(b'icns'))
            self.assertIsNone(bundle.icon(self.root / 'none.icns', app / 'Contents/Resources', 'X'))
            bundle.write_info(app, bundle.bundle_info(executable='S', bundle_id='org.example.s', name='S', display_name='S',
                                                     version='1', build='1', minimum_system='26.0', icon_file='Icon'))
            bundle.sign(app, 'org.example.s', deep=deep)
            bundle.verify_signature(app)
            self.assertIsNone(first_start.ask_launcher(app))
            shown = subprocess.run(['codesign', '-dr', '-', str(app)], capture_output=True, text=True)
            self.assertIn('designated => identifier "org.example.s"', shown.stdout + shown.stderr)


if __name__ == '__main__':
    unittest.main()
