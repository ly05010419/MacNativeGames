"""One game's own scripts by their bare names, whichever test ran before in the same process.

A game's scripts import each other by bare name, and 121 of those names are in more than one game's folder. GitHub runs half
of all the tests in one process and loads every test file first, so such a name may already stand for another game's script:
a test of Shredder's Revenge got Tears of the Kingdom's extract_exefs there, and nowhere else (2026-12-23)."""
import contextlib
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]


@contextlib.contextmanager
def scripts_of(folder):
    """The folder (named from the repository's) first on sys.path and its modules' names free; afterwards all as it was."""
    folder = ROOT / folder
    names = {script.stem for script in folder.glob('*.py')}
    path, others = list(sys.path), {name: sys.modules.pop(name) for name in names & set(sys.modules)}
    sys.path.insert(0, str(folder))
    try:
        yield
    finally:
        sys.path[:] = path
        for name in names:
            sys.modules.pop(name, None)
        sys.modules.update(others)
