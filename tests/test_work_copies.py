"""Some ports are copied into their work folder and compiled there: the copy has the code's files, no more and no less.

Tears of the Kingdom's copy is (build_app.prepare_work: 2026-11-13 an express update from main stopped on a source of another
branch that was built in the same work folder before). Their Makefiles compile whatever lies in runtime/ and the graphics
layer, so a file that the new code no longer has would be compiled into the game by every update of it."""
import importlib.util
from pathlib import Path
import re
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
#: The game -> the script that copies it, and how: script, work folder, the code to copy -> the copy.
COPIED = {
    'ark': ('build.py', lambda script, work, code: copy_with(script, 'GAME', code, lambda: script._ensure_work_tree(work))),
    'lm3': ('build.py', lambda script, work, code: script.copy_tree(work, code)),
    'mvdk': ('scripts/build_mvdk.py', lambda script, work, code: script.source_tree(work, work / 'logs', code)),
    'ori': ('build.py', lambda script, work, code: script.copy_tree(work, code)),
    'wonder': ('scripts/build_wonder.py', lambda script, work, code: script.source_tree(work, work / 'logs', code)),
}


def copy_with(script, name, value, copy):
    with mock.patch.object(script, name, value):
        return copy()


def load(game):
    file, copy = COPIED[game]
    spec = importlib.util.spec_from_file_location(f'{game}_work_copy', ROOT / 'games' / game / file)
    script = importlib.util.module_from_spec(spec)
    with mock.patch.object(sys, 'path', [str((ROOT / 'games' / game / file).parent), *sys.path]):
        spec.loader.exec_module(script)
    return script, copy


class WorkCopies(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix='copies-')).resolve()
        self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)

    @staticmethod
    def write(folder, files):
        for name, text in files.items():
            (folder / name).parent.mkdir(parents=True, exist_ok=True)
            (folder / name).write_text(text)

    def copied(self, tree):
        return {str(p.relative_to(tree)) for part in ('runtime', 'third_party') for p in (tree / part).rglob('*') if not p.is_dir()}

    def test_a_file_the_code_no_longer_has_goes_from_the_copy(self):
        for game in COPIED:
            with self.subTest(game=game):
                script, copy = load(game)
                here = self.root / game
                self.write(here / 'code', {'runtime/main.c': 'main', 'runtime/old.c': 'old', 'third_party/gone/x.c': 'x',
                                           'third_party/kept.h': 'kept'})
                self.write(here / 'shared', {'loader.c': 'shared'})
                (here / 'code/runtime/loader.c').symlink_to('../../shared/loader.c')   # as every link into shared/
                (here / 'work/logs').mkdir(parents=True)
                tree = copy(script, here / 'work', here / 'code')
                everything = {'runtime/main.c', 'runtime/old.c', 'runtime/loader.c', 'third_party/gone/x.c', 'third_party/kept.h'}
                self.assertEqual(self.copied(tree), everything)
                made = {'build/gfx/old.o': 'o', 'extracted/v1/exefs/main': 'code', 'rewritten/v1/main.patched.bin': 'r',
                        'tooling/cross/main.cpp': 'cpp', 'analysis/layout.json': '{}'}
                self.write(tree, made)
                (here / 'code/runtime/old.c').unlink()
                shutil.rmtree(here / 'code/third_party/gone')
                self.write(here / 'code', {'runtime/new.c': 'new'})
                self.assertEqual(copy(script, here / 'work', here / 'code'), tree)
                self.assertEqual(self.copied(tree), {'runtime/main.c', 'runtime/new.c', 'runtime/loader.c', 'third_party/kept.h'})
                self.assertEqual((tree / 'runtime/loader.c').read_text(), 'shared')
                self.assertFalse((tree / 'runtime/loader.c').is_symlink())
                self.assertEqual([name for name in made if not (tree / name).is_file()], [], 'what the build made there stays')

    def test_every_copy_is_asked(self):
        """A script that copies a game's folder with rsync is in the list above, or copies something else."""
        copying = set()
        for script in [*(ROOT / 'games').glob('*/build.py'), *(ROOT / 'games').glob('*/scripts/build_*.py')]:
            if re.search(r"'rsync'", script.read_text()):
                copying.add(script.relative_to(ROOT / 'games').parts[0])
        self.assertEqual(copying, set(COPIED))


if __name__ == '__main__':
    unittest.main()
