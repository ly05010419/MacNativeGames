"""The wait of a new app's first start is over before the player opens it, for every game.

The first program started in a new .app folder makes macOS read the whole app, once: a copy of Mario Kart 8 Deluxe (13 GB)
opened after 121 s with nothing on the screen, one of Ocarina of Time (35 GB) after 231 s, the second time both after 0.01 s
(2026-12-23). So the packaging of the Zelda games starts the app's launcher once itself, with --check, and puts the app that
was there back when the new one does not start (build_app.check_installed); tools/port_app/bundle.install_app does both for the
apps the other games put in place with it (tests/test_port_app.py InstalledApp). Both ask with tools/first_start.py. Ocarina
of Time and most of the ports did neither.

Here every game's launcher is made the way its packager makes it, put into a made-up app and asked: it must find the game,
and start nothing, write nothing and open no window. An old launcher that does not know the word would open its window or
start the game, so its source is read first."""
from concurrent.futures import ThreadPoolExecutor
import importlib.util
import os
from pathlib import Path
import plistlib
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
import build_app  # noqa: E402
from tools import first_start  # noqa: E402
from tools.port_app import bundle  # noqa: E402
import answering_app  # noqa: E402
from game_scripts import scripts_of  # noqa: E402

#: The launcher is part of the game's own program there (app/launcher.m runtime_app_launch): nothing to start by itself.
ONE_PROGRAM = ('totk', 'oot', 'fefw', 'cp77', 'ark')
#: Launchers that are shell scripts: they answer by starting a program of the app, for macOS looks at the app then.
SCRIPTS = ('lm3', 'ori', 'tmnt', 'dave')
#: No wait to take away: the app is two programs of a few megabytes, its game data outside it (a diagnostic app, README.md).
SMALL = ('xcx',)
ANSWER_S = 900   # for one answer: macOS checks new programs one after another, behind a whole app of another packaging too
WORK = '<work>'   # in the paths below: the work folder, which three of the games run from
#: The others, by game: the launcher's name, the program it starts and what else its check asks for (from Contents), its
#: keys of Info.plist, and how it is compiled when not by the game's Makefile ($(OUT)/launcher).
LAUNCHERS = {
    'acnh': dict(name='Animal Crossing', program='MacOS/acnh-native', source='scripts/acnh_app_launcher.c',
                 defines=['ACNH_DATA_FOLDER="ACNH-3.0.3"', 'ACNH_MODS_VERSION="acnh303"']),
    'alc': dict(name='Astral Chain', program='Resources/work/build/alc-native',
                needs=['Resources/work/rewritten/v101/main.patched.bin']),
    'by3': dict(name='Bayonetta 3', program=f'{WORK}/build/by3-native', info={'BY3WorkFolder': WORK}),
    'dread': dict(name='Metroid Dread', program=f'{WORK}/build/dread-native', info={'DreadWorkFolder': WORK}),
    'eow': dict(name='Echoes of Wisdom', program='Resources/game/build/eow-native', source='app/launcher.c',
                needs=['Resources/game/romfs/runtime-index.bin'], frameworks=['CoreFoundation']),
    'jamboree': dict(name='Jamboree', program='Resources/game/build/jamboree-native', source='app/launcher.c',
                     defines=['GAME_JAMBOREE=1', 'GAME_AOCX=1'], frameworks=['CoreFoundation'],
                     needs=[f'Resources/game/{f}' for f in (
                         'rewritten/local/main.patched.bin', 'rewritten/local/sdk.patched.bin', 'rewritten/local/subsdk0.patched.bin',
                         'rewritten/local/nro', 'romfs/romfs.bin', 'romfs/runtime-index.bin', 'fonts/0-standard.bfttf',
                         'build/shader-seed/seed-manifest.json', 'build/shader-service/totk_xlate', 'build/spirv-cross/spirv-cross')]),
    'kirby': dict(name='Kirby', program='MacOS/kirby-native', source='scripts/kirby_app_launcher.c'),
    'mj2013': dict(name='mj2013', program='Resources/game/build/mj2013-native', source='app/launcher.c',
                   needs=['Resources/game/rewritten/v0/main.patched.bin', 'Resources/game/romfs/romfs.bin']),
    'mk8dx': dict(name='MK8DX', program='Resources/game/build/mk8dx-native', source='app/launcher.c', frameworks=['CoreFoundation'],
                  needs=['Resources/game/rewritten/local/main.patched.bin', 'Resources/game/romfs/runtime-index.bin',
                         'Resources/game/mii-model/ShapeHigh.dat']),
    'mvdk': dict(name='MvDK', program='Resources/totk/build/totk-native', source='app/launcher.m', objective=True,
                 defines=['GAME_MVDK=1', 'GAME_WONDER=1']),
    'odyssey': dict(name='Odyssey', program='MacOS/odyssey-native', source='scripts/odyssey_app_launcher.c',
                    frameworks=['CoreFoundation']),
    'ot0': dict(name='Octopath Traveler 0', program='Resources/game/build/ot0-native-v105', info={'OT0Version': 'v105'}),
    'p5r': dict(name='P5R', program='Resources/game/build/p5r-native', source='app/launcher.c',
                needs=['Resources/game/rewritten/local/main.patched.bin', 'Resources/game/romfs/runtime-index.bin']),
    'pla': dict(name='Pokemon Legends Arceus', program='Resources/Work/build/pla-native', info={'PLAWorkFolder': 'Work'}),
    'pokesv': dict(name='Pokemon Violet', program='Resources/game/build/psv-native-v400', info={'PSVVersion': 'v400'}),
    'ssbu': dict(name='SSBU', program='Resources/totk/build/totk-native', source='app/launcher.m', objective=True),
    'unicorn': dict(name='Unicorn Overlord', program=f'{WORK}/build/unicorn-native', info={'UnicornWorkFolder': WORK}),
    'wonder': dict(name='Wonder', program='Resources/totk/build/totk-native', source='app/launcher.m', objective=True,
                   defines=['GAME_WONDER=1'], frameworks=['GameController', 'IOKit']),
    'xc3': dict(name='Xenoblade Chronicles 3', program='Resources/game/build/xc3-native-v221', info={'XC3Version': 'v221'}),
}
STARTED = '#!/bin/sh\necho "$0 $@" >> "$MNG_TEST_STARTED"\n'   # stands for a program: notes that it was started, by what words
NO_DEPS = [f'{name}=/none' for name in ('OPUS_PREFIX', 'VPX_PREFIX', 'OGG_PREFIX', 'VORBIS_PREFIX', 'OPUS', 'LIBVPX')]


def source_of(game):
    return ROOT / 'games' / game / LAUNCHERS[game].get('source', 'app/launcher.m')


def compiled(game, folder):
    """The game's launcher, made as its packager makes it. Returns the program."""
    spec, here = LAUNCHERS[game], ROOT / 'games' / game
    if 'source' not in spec:
        work = folder / game
        done = subprocess.run(['make', '-C', str(here), f'{work}/build/launcher', f'WORK={work}', f'PY={sys.executable}',
                               f'APP={folder / "apps" / game}.app', 'CODEC_ARCHIVES=', *NO_DEPS], capture_output=True, text=True)
        if done.returncode:
            raise AssertionError(f'{game}: {(done.stdout + done.stderr)[-1500:]}')
        return work / 'build/launcher'
    program = folder / f'{game}-launcher'
    if spec.get('objective'):   # scripts/build_<game>.py step_binary
        subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-O2', '-Wall', '-Ithird_party/d2r_gfx/gfx/nvn', '-Iruntime',
                        *(f'-D{d}' for d in spec.get('defines', ())), spec['source'],
                        *(a for f in ('AppKit', *spec.get('frameworks', ())) for a in ('-framework', f)), '-o', str(program)],
                       cwd=here, check=True)
    else:
        bundle.compile_launcher(source_of(game), program, defines=spec.get('defines', ()), frameworks=spec.get('frameworks', ()))
    return program


def version_of(game):
    """TOTK_GAME_VERSION as the launcher is compiled with it: these three compare it with the app's Info.plist."""
    defines = [f'-D{d}' for d in LAUNCHERS[game].get('defines', ())]
    words = subprocess.run(['xcrun', 'clang', '-E', '-dM', *defines, 'runtime/game_version.h'], cwd=ROOT / 'games' / game,
                           capture_output=True, text=True, check=True).stdout
    return re.search(r'#define TOTK_GAME_VERSION "([^"]+)"', words)[1]


class Asked(unittest.TestCase):
    """An app asked for --check, its programs stand-ins that note when they are started."""
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve()

    def ask(self, app, launcher):
        """(what the launcher did, the programs it started, what is in the player's home now)."""
        home, log = self.root / 'home', self.root / 'started.txt'
        shutil.rmtree(home, ignore_errors=True)
        home.mkdir()
        log.unlink(missing_ok=True)
        done = subprocess.run([str(app / 'Contents/MacOS' / launcher), '--check'], capture_output=True, text=True, timeout=ANSWER_S,
                              env={'HOME': str(home), 'CFFIXED_USER_HOME': str(home), 'PATH': '/usr/bin:/bin', 'MNG_TEST_STARTED': str(log)})
        return done, log.read_text().splitlines() if log.is_file() else [], sorted(str(p.relative_to(home)) for p in home.rglob('*'))

    def program(self, path):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(STARTED)
        path.chmod(0o755)
        return path


@unittest.skipUnless(shutil.which('xcrun') and shutil.which('make'), 'needs the Xcode command line tools')
class EveryLauncher(Asked):
    def app(self, game):
        """(the made-up app, the program its launcher starts)."""
        spec, contents, work = LAUNCHERS[game], self.root / game / 'G.app/Contents', self.root / game / 'work'
        place = lambda rel: work / rel.removeprefix(f'{WORK}/') if rel.startswith(WORK) else contents / rel
        (contents / 'MacOS').mkdir(parents=True)
        for rel in spec.get('needs', ()):
            place(rel).parent.mkdir(parents=True, exist_ok=True)
            place(rel).write_bytes(b'x')
        info = {'CFBundleExecutable': spec['name'], 'CFBundleIdentifier': f'org.example.{game}', 'CFBundlePackageType': 'APPL',
                **({'CFBundleShortVersionString': version_of(game)} if spec.get('objective') else {}),
                **{k: str(work) if v == WORK else v for k, v in spec.get('info', {}).items()}}
        (contents / 'Info.plist').write_bytes(plistlib.dumps(info))
        return contents.parent, self.program(place(spec['program']))

    def test_each_finds_the_game_and_starts_nothing(self):
        for game in LAUNCHERS:
            with self.subTest(game=game):
                self.assertIn('--check', bundle_source(game), f'{source_of(game)} does not know --check')
        known = [g for g in LAUNCHERS if '--check' in bundle_source(g)]
        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            programs = dict(zip(known, pool.map(lambda g: compiled(g, self.root / 'made'), known)))
        for game in known:
            with self.subTest(game=game):
                app, program = self.app(game)
                name = LAUNCHERS[game]['name']
                shutil.copy2(programs[game], app / 'Contents/MacOS' / name)
                done, started, home = self.ask(app, name)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                self.assertEqual(started, [], 'the game is not started')
                self.assertEqual(home, [], 'nothing is written in the player\'s folders')
                program.unlink()
                done, started, home = self.ask(app, name)
                self.assertNotEqual(done.returncode, 0, 'an app without its game program is not ready')
                self.assertEqual((started, home), ([], []))

    def setUp(self):
        super().setUp()
        (self.root / 'made/apps').mkdir(parents=True)


def bundle_source(game):
    """The launcher's source with the shared header its --check is in, when it has it from there."""
    text = source_of(game).read_text()
    shared = {'launcher_check_asked(argc, argv': 'app_launcher.h', 'launcher_only_checks(argc, argv': 'launcher_check.h'}
    return text + ''.join((source_of(game).parent / header).read_text() for call, header in shared.items() if call in text)


class ScriptLaunchers(Asked):
    """The launchers that are shell scripts: --check starts a program of the app (its SPIRV-Cross, which only prints its
    help), because macOS looks at an app when a program in it starts, and /bin/sh is not one."""
    def answers(self, app, launcher, game_program, cross):
        self.assertIn('--check', (app / 'Contents/MacOS' / launcher).read_text(), 'the launcher does not know --check')
        self.program(game_program)
        self.program(cross)
        done, started, home = self.ask(app, launcher)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        self.assertEqual([s.split('/')[-1] for s in started], ['spirv-cross --help'])
        self.assertEqual(home, [], 'nothing is written in the player\'s folders')
        cross.write_text('#!/bin/sh\nexit 3\n')
        self.assertNotEqual(self.ask(app, launcher)[0].returncode, 0, 'an app whose programs do not start is not ready')
        self.program(cross)
        game_program.unlink()
        self.assertNotEqual(self.ask(app, launcher)[0].returncode, 0, 'an app without its game program is not ready')

    @unittest.skipUnless(shutil.which('make') and shutil.which('zsh'), 'make and zsh of macOS')
    def test_luigis_mansion_3(self):
        tree = self.root / 'lm3'
        tree.mkdir()
        for entry in (ROOT / 'games/lm3').iterdir():
            if entry.name not in ('.venv', 'analysis', 'build', 'extracted', 'rewritten', 'tooling', 'user-data', 'work'):
                (tree / entry.name).symlink_to(entry)
        for name in ('build/lm3-native', 'build/shader-service/totk_xlate', 'build/spirv-cross/spirv-cross',
                     'rewritten/v120/main.patched.bin', 'extracted/v120/romfs/romfs.bin', 'extracted/firmware/shared-fonts/manifest.json'):
            self.program(tree / name)
        app = self.root / 'L.app'
        done = subprocess.run(['make', '-o', 'runtime', '-o', 'build/AppIcon.icns', 'app', f'APP={app}', 'SIGN=0', 'PY=/py', *NO_DEPS],
                              cwd=tree, capture_output=True, text=True, env={**os.environ, 'HOME': str(self.root / 'maker')})
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        game = app / 'Contents/Resources/game'
        self.answers(app, 'LM3', game / 'build/lm3-native', game / 'build/spirv-cross/spirv-cross')

    @unittest.skipUnless(shutil.which('zsh'), 'zsh of macOS')
    def test_ori(self):
        spec = importlib.util.spec_from_file_location('build_ori_first_start', ROOT / 'games/ori/scripts/build_ori.py')
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        ori, app = self.root / 'ori', self.root / 'O.app'
        for part in build.APP_PARTS:
            if part.startswith('build/') and '.' not in Path(part).name:
                self.program(ori / part)
            else:
                (ori / part).mkdir(parents=True)
        with mock.patch.object(build, 'ORI', ori), mock.patch.object(build, 'DATA', self.root / 'no-data'), \
                mock.patch.object(build, 'say'), mock.patch.object(build, 'port_app'), mock.patch.object(build.subprocess, 'run', wraps=self.no_codesign):
            build.make_app(app, self.root / 'no-icon.icns', '1.0.1')
        game = app / 'Contents/Resources/game'
        self.answers(app, 'game', game / 'build/ori-native', game / 'build/spirv-cross/spirv-cross')

    _run = staticmethod(subprocess.run)

    def no_codesign(self, command, **options):
        return subprocess.CompletedProcess(command, 0) if command[0] == 'codesign' else self._run(command, **options)

    def test_shredders_revenge(self):
        with scripts_of('games/tmnt/scripts'):
            from package_private import write_app_entry
        app = self.root / 'T.app'
        write_app_entry(app, 'a' * 64)
        game = app / 'Contents/Resources/game'
        self.answers(app, 'PlayTMNT', game / 'build/tmnt-native', game / 'build/spirv-cross/spirv-cross')


    @unittest.skipUnless(shutil.which('zsh'), 'zsh of macOS')
    def test_dave_the_diver(self):
        spec = importlib.util.spec_from_file_location('package_dave_first_start', ROOT / 'games/dave/scripts/package_app.py')
        package = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(package)
        app = self.root / 'D.app'
        entry = self.program(app / 'Contents/MacOS/Dave')
        entry.write_text(package.launcher())
        game = app / 'Contents/Resources/game'
        self.answers(app, 'Dave', game / 'build/dave-native', game / 'build/spirv-cross/spirv-cross')


class OneProgram(unittest.TestCase):
    def test_the_check_comes_before_anything_the_launcher_does(self):
        for game in ONE_PROGRAM:
            with self.subTest(game=game):
                text = (ROOT / 'games' / game / 'app/launcher.m').read_text()
                body = text[text.index('int runtime_app_launch('):]
                check = body.index('!strcmp(argv[1], "--check")')
                for later in ('make_dir(', 'show_error(', 'setenv(', 'NSApplication', 'NSAlert', 'NSUserDefaults'):
                    self.assertNotIn(later, body[:check], 'the check comes first')
                self.assertIn('return ok ? 0 : 1;', body[check:check + 900])


class EveryGame(unittest.TestCase):
    def test_every_game_with_an_app_is_asked_here(self):
        made = {p.parent.name for p in (ROOT / 'games').glob('*/build.py')}
        made |= {p.parents[1].name for p in (ROOT / 'games').glob('*/scripts/package_app.py')} | {'totk'}
        self.assertEqual(sorted(made - set(LAUNCHERS) - set(SCRIPTS) - set(ONE_PROGRAM) - set(SMALL)), [],
                         'a new game: its launcher answers --check, and it is in one of the lists above')


def answering(app, answer, name='Game', bundle_id='org.example.game'):
    return answering_app.answering(app, answer, name, bundle_id, log=True)


class CheckInstalled(unittest.TestCase):
    """build_app.check_installed: the end of every packaging and update that puts an app in place with build_app.install_app."""
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve()
        self.said, self.registered = [], []
        for patch in (mock.patch.object(build_app, 'say', side_effect=self.said.append),
                      mock.patch.object(build_app, 'register_app', side_effect=lambda app, logs: self.registered.append(app)),
                      mock.patch.object(build_app, 'remove_in_background', side_effect=shutil.rmtree)):
            patch.start()
            self.addCleanup(patch.stop)

    def asked(self):
        log = self.root / 'asked.txt'
        return log.read_text().splitlines() if log.is_file() else []

    def beside(self):
        return sorted(p.name for p in self.root.iterdir())

    def replace(self, answer):
        """The installed app replaced by one that answers so; what install_app left to delete."""
        out = answering(self.root / 'My Game.app', 'exit 0')
        (out / 'Contents/version').write_text('the installed one')
        new = answering(self.root / 'New.app', answer)
        (new / 'Contents/version').write_text('the new one')
        replaced = []
        build_app.install_app(new, out, verify=lambda app: True, remove=replaced.append)
        return out, replaced

    def test_it_is_started_once_and_only_to_check(self):
        app = answering(self.root / 'My Game.app', 'exit 0', name='The Game')   # the program Info.plist names, spaces and all
        build_app.check_installed(app, self.root, [], '4/4 app: ')
        self.assertEqual(self.asked(), ['--check'])
        self.assertEqual(self.registered, [app])
        self.assertRegex(self.said[1], r'^4/4 app: macOS checks the app once')   # the wait is explained before it starts
        self.assertRegex(self.said[2], r'^   checked in \d+ s$')

    def test_a_new_app_that_does_not_start_stops_the_build_with_its_words(self):
        app = answering(self.root / 'My Game.app', 'echo missing game files; exit 1')
        with self.assertRaisesRegex(build_app.BuildError, r'^the app does not start: missing game files$'):
            build_app.check_installed(app, self.root, [])
        self.assertTrue(app.is_dir())   # there was none before it; its log and its files are there to look at

    def test_an_app_that_says_nothing_stops_the_build_too(self):
        with self.assertRaisesRegex(build_app.BuildError, 'the app does not start: exit 7'):
            build_app.check_installed(answering(self.root / '7.app', 'exit 7'), self.root, [])

    def test_a_check_that_was_ended_from_outside_is_asked_again(self):
        """The site's report 1968: SIGKILL after 315 s of macOS reading the app; that is no answer of the app's."""
        app = answering(self.root / 'ended once.app', 'test -e "$0.ended" && exit 0; touch "$0.ended"; kill -KILL $$')
        with mock.patch('builtins.print') as said:
            build_app.check_installed(app, self.root, [])
        self.assertEqual(self.asked(), ['--check', '--check'])
        self.assertIn('ended by SIGKILL', ' '.join(str(c.args[0]) for c in said.call_args_list if c.args))

    def test_what_macos_wrote_about_it_is_said(self):
        """Report 2091: "ended by SIGKILL, twice", and no word of why."""
        app, reports = answering(self.root / 'refused.app', 'kill -KILL $$'), self.root / 'reports'
        reports.mkdir()
        name = first_start.plistlib.loads((app / 'Contents/Info.plist').read_bytes())['CFBundleExecutable']
        body = '{"app_name":"x"}\n{"termination": {"namespace": "CODESIGNING", "indicator": "Invalid Page"}}'
        old = reports / f'{name}-old.ips'
        old.write_text(body.replace('Invalid Page', 'of an earlier start'))
        os.utime(old, (1, 1))
        (reports / f'{name}-a-half.ips').write_text('{"app_name"')
        with mock.patch('builtins.print'), mock.patch.object(first_start, 'REPORTS', reports), \
                mock.patch.object(first_start, 'macos_log', return_value=''), \
                mock.patch.object(first_start, 'REPORT_WAIT_S', 0.3):
            self.assertRegex(first_start.ask_launcher(app), 'ended by SIGKILL, twice$')
            os.utime(reports / f'{name}-a-half.ips', (time.time() + 60,) * 2)
            (reports / f'{name}-new.ips').write_text(body)
            os.utime(reports / f'{name}-new.ips', (time.time() + 60,) * 2)   # written after the check began
            self.assertRegex(first_start.ask_launcher(app), 'SIGKILL, twice, macOS: CODESIGNING, Invalid Page$')

    def test_without_a_report_macos_log_is_asked(self):
        """Report 2215: SIGKILL twice, and macOS had made no report of it."""
        lines = ('Timestamp  Ty Process\n2026-12-30 19:25:01 Df syspolicyd: reading Refused\n'
                 '2026-12-30 19:25:02 Df kernel: AMFI: Refused rejected\n')
        with mock.patch.object(first_start, 'REPORTS', self.root), mock.patch.object(first_start, 'REPORT_WAIT_S', 0), \
                mock.patch.object(first_start.subprocess, 'run', return_value=mock.Mock(stdout=lines, stderr='', returncode=0)) as run:
            self.assertEqual(first_start.macos_reason('Refused', 0), ', macOS log: 2026-12-30 19:25:02 Df kernel: AMFI: Refused rejected')
            self.assertEqual(run.call_args.args[0][:2], ['/usr/bin/log', 'show'])
            run.side_effect = first_start.subprocess.TimeoutExpired('log', 60)
            self.assertEqual(first_start.macos_reason('Refused', 0), '')

    def test_the_words_macos_refuses_a_program_with_are_kept(self):
        """Reports 2394 and 2403 had SIGKILL twice and nothing of the log: these two lines, from macOS 27.2, were left out."""
        policy = 'kernel: (AppleSystemPolicy) ASP: Security policy would not allow process: 148, /A.app/Contents/MacOS/Game'
        limits = 'kernel: (AppleMobileFileIntegrity) AMFI: Launch Constraint Violation (enforcing), /A.app/Contents/MacOS/Game'
        for lines, said in ((f'Timestamp\n{policy}\nkernel: Game exited\n', f', macOS log: {policy}'),
                            (f'Timestamp\n{limits}\n', f', macOS log: {limits}'),
                            ('Timestamp\nkernel: Game exited\n', ', macOS log: kernel: Game exited'),   # no such word: its last lines
                            ('Timestamp\n', ', macOS log: nothing about it')):
            with mock.patch.object(first_start.subprocess, 'run', return_value=mock.Mock(stdout=lines, stderr='', returncode=0)):
                self.assertEqual(first_start.macos_log('Game', 0), said)
        with mock.patch.object(first_start.subprocess, 'run',
                               return_value=mock.Mock(stdout='', stderr='log: Could not open local log store', returncode=64)):
            self.assertEqual(first_start.macos_log('Game', 0), ', macOS log: log: Could not open local log store')

    def test_an_app_whose_check_is_ended_twice_stops_the_build(self):
        app = answering(self.root / 'ended.app', 'kill -KILL $$')
        with mock.patch('builtins.print'), self.assertRaisesRegex(build_app.BuildError, 'ended by SIGKILL, twice'):
            build_app.check_installed(app, self.root, [])
        self.assertEqual(self.asked(), ['--check', '--check'])

    def test_an_app_macos_is_still_reading_stays(self):
        """The site's reports 1020 and 1674: 30 minutes without an answer ended the build as "does not start"."""
        app = answering(self.root / 'slow.app', 'sleep 20')
        with mock.patch.object(first_start, 'CHECK_ONCE_S', 0.5), mock.patch('builtins.print') as said:
            build_app.check_installed(app, self.root, [])
        self.assertTrue(app.is_dir())
        self.assertIn('The app is complete and stays', ' '.join(str(c.args[0]) for c in said.call_args_list if c.args))

    def test_a_launcher_macos_does_not_start_stops_the_build_too(self):
        app = answering(self.root / 'My Game.app', 'exit 0')
        (app / 'Contents/MacOS/Game').chmod(0o644)
        with self.assertRaisesRegex(build_app.BuildError, 'the app does not start: .*Permission denied'):
            build_app.check_installed(app, self.root, [])

    def test_an_app_that_names_no_launcher_stops_the_build_too(self):
        app = self.root / 'My Game.app'
        (app / 'Contents').mkdir(parents=True)
        for info in (None, b'not a list', plistlib.dumps({'CFBundleIdentifier': 'org.example.game'})):
            if info:
                (app / 'Contents/Info.plist').write_bytes(info)
            with self.subTest(info=info), self.assertRaisesRegex(build_app.BuildError, 'the app does not start: .*Info.plist'):
                build_app.check_installed(app, self.root, [])

    def test_the_replaced_app_goes_once_the_new_one_answered(self):
        out, replaced = self.replace('exit 0')
        self.assertEqual(len(replaced), 1)
        self.assertTrue(replaced[0].is_dir())   # until then it is there to be put back
        build_app.check_installed(out, self.root, replaced)
        self.assertEqual((out / 'Contents/version').read_text(), 'the new one')
        self.assertEqual(self.beside(), ['My Game.app', 'asked.txt'])

    def test_the_app_before_it_goes_back_when_the_new_one_does_not_start(self):
        out, replaced = self.replace('echo wrong game data; exit 1')
        folder = out.stat().st_ino
        with self.assertRaisesRegex(build_app.BuildError, r'the new app does not start \(wrong game data\); the previous app was put back'):
            build_app.check_installed(out, self.root, replaced)
        self.assertEqual((out / 'Contents/version').read_text(), 'the installed one')
        self.assertEqual(out.stat().st_ino, folder)   # the folder macOS knows
        self.assertEqual(self.registered, [out, out])   # the Finder learns of the one that is there now
        self.assertEqual(self.beside(), ['My Game.app', 'asked.txt'])   # nothing of the refused one is left

    def test_stopped_while_macos_reads_it_the_app_is_what_it_was(self):
        """The Launcher's Stop (SIGINT) in those minutes left the replaced app beside the new one until the next packaging."""
        out, replaced = self.replace('exit 0')
        with mock.patch.object(first_start, 'ask_launcher', side_effect=KeyboardInterrupt), self.assertRaises(KeyboardInterrupt):
            build_app.check_installed(out, self.root, replaced)
        self.assertEqual((out / 'Contents/version').read_text(), 'the installed one')
        self.assertEqual(self.registered, [out, out])
        self.assertEqual(self.beside(), ['My Game.app'])

    def test_stopped_while_macos_reads_a_first_app_it_stays(self):
        """There was none before it, and it is whole: nothing to put back, and minutes to an hour of packaging to lose."""
        app = answering(self.root / 'My Game.app', 'exit 0')
        with mock.patch.object(first_start, 'ask_launcher', side_effect=KeyboardInterrupt), self.assertRaises(KeyboardInterrupt):
            build_app.check_installed(app, self.root, [])
        self.assertEqual(self.beside(), ['My Game.app'])

    def test_what_an_earlier_packaging_left_goes_in_both_cases(self):
        for answer in ('exit 0', 'exit 1'):
            with self.subTest(answer=answer):
                (self.root / 'My Game.app.replaced-1').mkdir()   # of a packaging that was killed
                out, replaced = self.replace(answer)
                try:
                    build_app.check_installed(out, self.root, replaced)
                except build_app.BuildError:
                    pass
                self.assertEqual(self.beside(), ['My Game.app', 'asked.txt'])
                shutil.rmtree(out)


class EveryPackager(unittest.TestCase):
    """Whoever puts an app in place asks it there. tools/port_app/bundle.install_app asks by itself; build_app.install_app
    leaves it to its caller, which may have more to say and to do between the two."""
    ASKING = {'games/ori/build.py', 'games/ot0/build.py', 'tools/port_app/bundle.py'}   # bundle.install_app

    def sources(self):
        listed = subprocess.run(['git', '-C', str(ROOT), 'ls-files', '--cached', '--others', '--exclude-standard', '*.py'],
                                capture_output=True, text=True, check=True).stdout.split('\n')
        return [p for p in listed if p and not re.search(r'(^|/)tests/', p) and (ROOT / p).is_file()]

    def test_an_app_put_in_place_is_asked_there(self):
        callers = {}
        for path in self.sources():
            text = (ROOT / path).read_text()
            calls = [m.end() for m in re.finditer(r'(?<!def )\binstall_app\(', text)]
            if calls:
                callers[path] = [text[at:at + 900] for at in calls]
        self.assertGreaterEqual(len(callers), 10)
        for path, tails in callers.items():
            for tail in tails:
                with self.subTest(path=path):
                    if path in self.ASKING:
                        continue
                    self.assertRegex(tail, r'^[^)]*remove=replaced\.append\)', 'what it replaced stays until the new app answered')
                    if path == 'build_app.py':   # step_app gives the list to the three builds below
                        self.assertRegex(tail, r'\n    return replaced\n')
                    else:
                        self.assertRegex(tail, r'\bcheck_installed\([^)]*,\s*replaced\)')

    def test_each_build_of_build_app_asks(self):
        text = (ROOT / 'build_app.py').read_text()
        calls = [m.start() for m in re.finditer(r'(?<!def )\bstep_app\(', text)]
        self.assertEqual(len(calls), 3)   # a Switch 2 game, Breath of the Wild, Tears of the Kingdom
        for at in calls:
            self.assertEqual(text[:at].rsplit('\n', 1)[1].strip(), 'replaced =')
            self.assertRegex(text[at:at + 900], r"\bcheck_installed\(out, logs, replaced, '4/4 app: '\)")

    @unittest.skipUnless(sys.platform == 'darwin', 'codesign')
    def test_dread_is_asked_in_its_place_and_the_app_before_it_goes_back(self):
        """games/dread/scripts/dread_bundle.py publish, for real but for macOS's registration of the app."""
        with scripts_of('games/dread/scripts'):
            import dread_bundle
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(build_app, 'say'), \
                mock.patch.object(build_app, 'register_app') as registered, \
                mock.patch.object(build_app, 'remove_in_background', side_effect=shutil.rmtree):
            root = Path(folder).resolve()
            out = root / 'Metroid Dread.app'

            def publish(answer):
                new = answering(root / 'new' / 'Metroid Dread.partial.app', answer, 'Metroid Dread', 'org.macnativegames.dread')
                subprocess.run(['codesign', '--force', '--sign', '-', str(new)], check=True, capture_output=True)
                asked = root / 'new/asked.txt'
                asked.unlink(missing_ok=True)
                with mock.patch.dict(os.environ, {'DM_DREAD_PROFILE': str(root / 'profile')}):
                    try:
                        dread_bundle.publish(new, out, root / 'logs')
                    finally:
                        shutil.rmtree(root / 'new/Metroid Dread.partial.app', ignore_errors=True)
                        self.assertEqual(asked.read_text().splitlines(), ['--check'])
            publish('exit 0')
            publish('exit 0; # the second')
            with self.assertRaisesRegex(build_app.BuildError, r'the new app does not start \(no game data\); the previous app was put back'):
                publish('echo no game data; exit 1')
            self.assertIn('# the second', (out / 'Contents/MacOS/Metroid Dread').read_text())
            self.assertEqual({call.args[0] for call in registered.mock_calls}, {out})
            self.assertEqual(sorted(p.name for p in root.iterdir()), ['Metroid Dread.app', 'new', 'profile'])


if __name__ == '__main__':
    unittest.main()
