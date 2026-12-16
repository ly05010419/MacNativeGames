"""No game folder brings a copy of code another game or shared/ already has (user 2026-12-10: "这个规矩 去掉 我们正在逐步统一"
— the old rule that every game carries its own copy of the runtime, graphics layer and rewriter is gone).

A file under games/<game>/ whose bytes equal the file at the same path in another game folder, or in shared/, is a copy:
link it to shared/ (C, Objective-C, assembly and headers find their includes from the link's own folder, so a link
behaves as the copy did), or, when only a few lines differ, keep one file and put the difference behind GAME_<name>.
#2526 was a 60,000-line copy of games/aocx with a few hundred lines changed; the day it was copied it already missed a
fix the other ports got.

The copies that were there on 2026-12-10, after the byte-identical C files became links, are listed in
tests/copied_code_existing.txt: other versions of a file shared/ holds one version of, and Python scripts (Python sets
sys.path[0] to the real folder of a linked script, so those need a shared module, not a link). The list only shrinks:
a new copy fails, and so does a listed file that is no longer a copy (take its line out)."""
import collections
import hashlib
import os
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
EXISTING = ROOT / 'tests/copied_code_existing.txt'
CODE = {'.c', '.h', '.m', '.mm', '.S', '.s', '.inc', '.metal', '.cpp', '.hpp', '.py', '.swift', '.sh'}
# translators have their own gate (tools/translator_changes.json); per-game tests may look alike on purpose
SKIP = re.compile(r'(^|/)prebuilt/|xlate|dmsh_chain\.h$|nxnative|(^|/)tests?/|__pycache__')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def game_files(root=ROOT):
    """{relative path: {digest: [game, ...]}} for the regular code files of every game folder, not through links."""
    found = collections.defaultdict(lambda: collections.defaultdict(list))
    games = root / 'games'
    for game in sorted(os.listdir(games)):
        folder = games / game
        if folder.is_symlink() or not folder.is_dir():
            continue
        for top, dirs, files in os.walk(folder):
            dirs[:] = sorted(d for d in dirs if not (Path(top) / d).is_symlink())
            for name in files:
                path = Path(top) / name
                rel = path.relative_to(folder).as_posix()
                if path.is_symlink() or path.suffix not in CODE or SKIP.search(rel):
                    continue
                found[rel][digest(path)].append(game)
    return found


def copies(root=ROOT):
    """'<game>/<path>' of every file equal to another game's file at the same path, or to shared/<path>."""
    out = set()
    for rel, versions in game_files(root).items():
        shared = root / 'shared' / rel
        shared_digest = digest(shared) if shared.is_file() else None
        for d, games in versions.items():
            if len(games) > 1 or d == shared_digest:
                out.update(f'{g}/{rel}' for g in games)
    return out


def listed():
    return {line.strip() for line in EXISTING.read_text().splitlines() if line.strip() and not line.startswith('#')}


class NoCopiedCode(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.copies, cls.listed = copies(), listed()

    def test_no_new_copy(self):
        new = sorted(self.copies - self.listed)
        self.assertEqual(new, [], 'these game files are byte-for-byte copies of another game\'s or shared/\'s file at '
                         'the same path: link them to shared/ (C / ObjC / asm / headers) or share one file with '
                         'GAME_<name> switches, never a copy (rules.md 2026-12-10)')

    def test_the_list_only_shrinks(self):
        gone = sorted(self.listed - self.copies)
        self.assertEqual(gone, [], f'no longer copies: take these lines out of {EXISTING.name}')

    def test_the_rule_catches_a_copy(self):
        # the check itself: a folder copied from another game is found, a linked one is not
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for g in ('a', 'b', 'c'):
                (root / 'games' / g / 'runtime').mkdir(parents=True)
            (root / 'shared/runtime').mkdir(parents=True)
            (root / 'shared/runtime/ipc.c').write_text('int ipc;\n')
            (root / 'games/a/runtime/loader.c').write_text('int loader;\n')
            (root / 'games/b/runtime/loader.c').write_text('int loader;\n')          # copied from a
            (root / 'games/c/runtime/loader.c').write_text('int loader_c;\n')        # its own
            (root / 'games/a/runtime/ipc.c').write_text('int ipc;\n')                # a copy of shared/
            os.symlink('../../../shared/runtime/ipc.c', root / 'games/b/runtime/ipc.c')
            self.assertEqual(copies(root), {'a/runtime/loader.c', 'b/runtime/loader.c', 'a/runtime/ipc.c'})


if __name__ == '__main__':
    unittest.main()
