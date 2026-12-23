"""Which code each game's app is made of (tools/game_code.py): MNG Launcher offers an update of a game only when the newest
code is another one for that game (user 2026-12-08: "只有需要更新的时候 显示蓝色"; 2026-12-22: new code comes without a new
Launcher). A file left out by mistake is a fix the player is never offered, so the last tests read the builds."""
import ast
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))

from tools import game_code  # noqa: E402
from tools.builder_jobs import repo as launcher_repo  # noqa: E402

GAMES = {'one': 'Game One', 'two': 'Game Two', 'both': 'A game on the code of game one'}
FOLDERS = {'one': ('one',), 'two': ('two',), 'both': ('one', 'both')}


class Small(unittest.TestCase):
    """A repository of three games: every change is told to the games it is for, and to no other."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.git('init', '-q', '-b', 'main')
        self.write('build_app.py', 'print("build")')
        self.write('README.md', 'words')
        self.write('docs/install.md', 'words')
        self.write('tests/test_x.py', 'pass')
        self.write('launcher/Sources/Window.swift', 'window')
        self.write('tools/deps/pins.py', 'PINS = {}')
        self.write('tools/builder/mods.py', 'the Mods page')
        self.write('shared/runtime/sound.h', 'sound')
        self.write('shared/runtime/deep.h', 'deep')
        self.write('shared/runtime/nobody.h', 'linked by no game')
        self.write('shared/gfx/layer.m', 'layer')
        for game in ('one', 'two', 'both'):
            self.write(f'games/{game}/build.py', f'print("{game}")')
            self.write(f'games/{game}/assets/shader_list.tsv', f'{game}\n')
        self.write('games/one/ios/App.swift', 'phone')
        self.write('games/one/tests/test_one.py', 'pass')
        self.link('games/one/runtime/sound.h', '../../../shared/runtime/sound.h')
        self.link('games/one/runtime/layer', '../../../shared/gfx')           # a folder
        self.link('games/two/runtime/deep.h', '../../one/runtime/deep.h')      # a link to a link
        self.link('games/one/runtime/deep.h', '../../../shared/runtime/deep.h')
        self.before = self.commit()

    def git(self, *args):
        env = {**os.environ, 'GIT_CONFIG_GLOBAL': '/dev/null', 'GIT_CONFIG_SYSTEM': '/dev/null',
               'GIT_AUTHOR_NAME': 'T', 'GIT_AUTHOR_EMAIL': 't@example.invalid',
               'GIT_COMMITTER_NAME': 'T', 'GIT_COMMITTER_EMAIL': 't@example.invalid'}
        return subprocess.run(['git', '-C', str(self.root), *args], capture_output=True, text=True, check=True, env=env).stdout

    def write(self, path, data):
        path = self.root / path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(data)

    def link(self, path, target):
        path = self.root / path
        path.parent.mkdir(parents=True, exist_ok=True)
        path.symlink_to(target)

    def commit(self):
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'x')
        return self.digests()

    def digests(self, commit='HEAD'):
        code = game_code.Code(self.root, commit)
        return {game: code.digest(code.of(game, GAMES, FOLDERS)) for game in GAMES}

    def changed(self):
        after = self.commit()
        return {game for game in GAMES if after[game] != self.before[game]}

    def test_words_tests_the_window_and_the_phone_change_no_game(self):
        for path in ('README.md', 'docs/install.md', 'tests/test_x.py', 'launcher/Sources/Window.swift', 'games/one/ios/App.swift',
                     'games/one/tests/test_one.py', 'tools/builder/mods.py'):
            with self.subTest(path):
                self.write(path, 'other ' + path)
                self.assertEqual(self.changed(), set())

    def test_the_build_script_and_the_pins_change_every_game(self):
        for path in ('build_app.py', 'tools/deps/pins.py'):
            with self.subTest(path):
                self.write(path, 'other ' + path)
                self.assertEqual(self.changed(), set(GAMES))
                self.before = self.digests()

    def test_a_shared_file_changes_the_games_that_link_it(self):
        self.write('shared/runtime/sound.h', 'louder')
        self.assertEqual(self.changed(), {'one', 'both'})

    def test_a_file_in_a_linked_folder_counts(self):
        self.write('shared/gfx/layer.m', 'faster')
        self.assertEqual(self.changed(), {'one', 'both'})
        self.before = self.digests()
        self.write('shared/gfx/new.m', 'a new one')
        self.assertEqual(self.changed(), {'one', 'both'})

    def test_a_link_through_another_game_counts(self):
        self.write('shared/runtime/deep.h', 'deeper')
        self.assertEqual(self.changed(), set(GAMES))

    def test_a_shared_file_no_game_links_counts_for_all(self):
        """Read by some other way than a link: said once too often rather than never."""
        self.write('shared/runtime/nobody.h', 'other')
        self.assertEqual(self.changed(), set(GAMES))

    def test_a_game_s_folder_changes_the_games_built_from_it(self):
        self.write('games/two/build.py', 'other')
        self.assertEqual(self.changed(), {'two'})
        self.before = self.digests()
        self.write('games/one/build.py', 'other')
        self.assertEqual(self.changed(), {'one', 'both'})

    def test_new_shaders_of_a_game_are_its_alone(self):
        """The list in another game's folder is not read by a game with a folder of its own (Pokopia, Bananza)."""
        self.write('games/one/assets/shader_list.tsv', 'one\nmore\n')
        self.assertEqual(self.changed(), {'one'})
        self.before = self.digests()
        self.write('games/both/assets/shader_list.tsv', 'both\nmore\n')
        self.assertEqual(self.changed(), {'both'})

    def test_a_file_taken_away_and_one_made_a_program_count(self):
        (self.root / 'games/two/runtime/deep.h').unlink()
        self.assertEqual(self.changed(), {'two'})
        self.before = self.digests()
        (self.root / 'games/two/build.py').chmod(0o755)
        self.assertEqual(self.changed(), {'two'})

    def test_going_back_is_the_same_code_again(self):
        self.write('games/two/build.py', 'other')
        self.commit()
        self.write('games/two/build.py', 'print("two")')
        self.assertEqual(self.commit(), self.before)

    def test_the_record_names_the_commit_and_counts_up(self):
        first = game_code.record(self.root)
        self.assertEqual((first['schema'], first['number']), (1, 1))
        self.assertEqual(first['commit'], self.git('rev-parse', 'HEAD').strip())
        self.assertEqual(set(first['games']), set(launcher_repo.GAMES))
        self.write('README.md', 'other')
        self.commit()
        second = game_code.record(self.root)
        self.assertEqual(second['number'], 2)
        self.assertEqual(second['games'], first['games'])
        self.assertEqual(game_code.record(self.root, 'HEAD~1'), first)
        (self.root / game_code.FILE).write_text(json.dumps(second))
        self.assertEqual(game_code.read(self.root), second)

    def test_a_clone_without_the_whole_history_gives_no_number(self):
        """It would count too few commits, and players would be offered older code as newer (2026-12-23: 1 for a number of
        thousands in GitHub's one-commit checkout)."""
        self.write('README.md', 'other')
        self.commit()
        with tempfile.TemporaryDirectory() as folder:
            for depth, whole in (('--depth=1', False), ('--depth=9', True)):   # nine is more than there are: the whole history
                clone = Path(folder, depth)
                subprocess.run(['git', 'clone', '-q', depth, self.root.as_uri(), str(clone)], check=True)
                if whole:
                    self.assertEqual(game_code.record(clone), game_code.record(self.root))
                else:
                    with self.assertRaisesRegex(ValueError, 'git fetch --unshallow'):
                        game_code.record(clone)

    def test_a_source_without_a_record_or_with_a_broken_one_has_none(self):
        self.assertIsNone(game_code.read(self.root))
        for bad in ('', '[]', '{}', '{"schema": 2, "commit": "a", "games": {}}', '{"schema": 1, "commit": 5, "games": {}}',
                    '{"schema": 1, "commit": "a", "games": []}'):
            (self.root / game_code.FILE).write_text(bad)
            self.assertIsNone(game_code.read(self.root), bad)


def modules(path):
    """The repository's tools modules a Python file imports, and the 'tools/…' files its strings name: paths."""
    out = set()
    try:
        tree = ast.parse(path.read_text())
    except (SyntaxError, UnicodeDecodeError):
        return out
    documents = {id(node.body[0].value) for node in ast.walk(tree)
                 if isinstance(node, (ast.Module, ast.FunctionDef, ast.ClassDef)) and node.body
                 and isinstance(node.body[0], ast.Expr)}
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            out |= {alias.name.replace('.', '/') for alias in node.names if alias.name.startswith('tools.')}
        elif isinstance(node, ast.ImportFrom) and node.level == 0 and (node.module or '').split('.')[0] == 'tools':
            base = node.module.replace('.', '/')
            out |= {f'{base}/{alias.name}' for alias in node.names} | {base}
        elif isinstance(node, ast.Constant) and isinstance(node.value, str) and id(node) not in documents:
            if node.value.startswith('tools/') and ' ' not in node.value:
                out.add(node.value.removesuffix('.py'))
    return out


class TheRepository(unittest.TestCase):
    """The games of the Launcher, as they are built now."""
    # code that names a tool its game never runs, and why
    NOT_RUN = {
        ('tools/deps/offline_pack.py', 'tools/builder'): "the release's check of its own offline store",
        ('games/totk/scripts/make_botw_button_icons.py', 'tools/builder'): 'the icons page: Tears of the Kingdom, Breath of the Wild (PAGE_GAMES)',
        ('games/totk/scripts/make_mod_manifest.py', 'tools/builder'): 'a mod of theirs (PAGE_GAMES)',
    }

    @classmethod
    def setUpClass(cls):
        cls.code = game_code.Code(REPO)
        cls.sets = {game: cls.code.of(game, launcher_repo.GAMES, launcher_repo.GAME_FOLDERS) for game in launcher_repo.GAMES}

    def test_every_game_has_code_of_its_own(self):
        digests = game_code.games_of(REPO)
        self.assertEqual(set(digests), set(launcher_repo.GAMES))
        self.assertEqual(len(set(digests.values())), len(digests))
        for game, digest in digests.items():
            self.assertRegex(digest, r'^[0-9a-f]{16}$', game)

    def test_what_is_left_out_is_there(self):
        """A name that no longer exists hides nothing: it goes from the list."""
        top = {path.split('/')[0] for path in self.code.files}
        self.assertLessEqual(game_code.TOP, top)
        for tool in game_code.TOOLS + game_code.PAGE_TOOLS + game_code.BUILD_TOOLS:
            self.assertTrue((REPO / tool).exists(), tool)
        self.assertLessEqual(set(game_code.PAGE_GAMES), set(launcher_repo.GAMES))

    def test_what_a_game_s_code_imports_counts_for_it(self):
        """Every tools module a build imports, or tool it starts, is part of the game's code: found on the first day by
        this (tools/c1_bounds.py of Ocarina of Time was on the list of what makes no app)."""
        read = {path: modules(REPO / path) for path in set().union(*self.sets.values())
                if path.endswith('.py') and path not in self.code.links and (REPO / path).is_file()}
        missing = set()
        for game, paths in self.sets.items():
            for path in paths & set(read):
                for named in read[path]:
                    for file in (f for f in (named + '.py', named + '/__init__.py', named) if f in self.code.files):
                        # a package's own first file says what is in it and does nothing: named with the module it holds
                        said = file.endswith('/__init__.py') or any(path == p and file.startswith(f) for p, f in self.NOT_RUN)
                        if file not in paths and not said:
                            missing.add((game, path, file))
        self.assertEqual(sorted(missing), [])

    def test_what_a_makefile_names_counts_for_it(self):
        """The Makefiles reach other folders through links; a path out of the game's folder is to tools/deps, or counts."""
        import re
        missing = set()
        for game, paths in self.sets.items():
            for path in paths:
                if not path.endswith('Makefile') or path in self.code.links:
                    continue
                folder = path.rsplit('/', 1)[0]
                for named in re.findall(r'\.\./\.\./((?:shared|tools|zeldaVR|games)/[\w./-]+)', (REPO / path).read_text()):
                    named = named.rstrip('./')
                    here = [f for f in self.code.files if f == named or f.startswith(named + '/')]
                    if here and not any(f in paths for f in here):
                        missing.add((game, folder, named))
        self.assertEqual(missing, set())

    def test_the_vr_layer_is_compiled_into_the_games_that_link_it(self):
        layer = {path for path in self.code.files if path.startswith('zeldaVR/gfx/')}
        self.assertTrue(layer)
        for game in ('totk', 'botw', 'oot', 'fefw', 'ark'):
            self.assertLessEqual(layer, self.sets[game], game)
        self.assertFalse(layer & self.sets['p5r'])

    def test_the_mods_page_counts_for_the_games_that_run_it_while_playing(self):
        for page in ('tools/builder/mod_library.py', 'tools/builder_jobs/tab_mods.py'):
            self.assertEqual({game for game, paths in self.sets.items() if page in paths}, set(game_code.PAGE_GAMES))
        for window in ('tools/builder_jobs/installed.py', 'tools/builder_jobs/build_job.py', 'tools/builder_jobs/checks.py'):
            self.assertFalse([game for game, paths in self.sets.items() if window in paths], window)

    def test_the_translators_count(self):
        for game, folder in (('totk', 'totk'), ('oot', 'oot'), ('dkb', 'dkb')):
            self.assertIn(f'games/{folder}/prebuilt/macos-arm64/totk_xlate', self.sets[game])

    def test_the_command_line_prints_the_record(self):
        done = subprocess.run([sys.executable, '-B', str(REPO / 'tools/game_code.py')], capture_output=True, text=True, cwd='/')
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(json.loads(done.stdout)['games'], game_code.games_of(REPO))


if __name__ == '__main__':
    unittest.main()
