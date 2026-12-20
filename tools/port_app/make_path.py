"""The work folder as make can name it (issue #2284; first games/oot/build.py, #2045, and games/ssbu, 2026-10-24).

make splits every target and prerequisite name at spaces, and MNG Launcher's default work folder sits next to the game,
named after it ("/Volumes/Games/Super Mario Odyssey/build/odyssey"). The recipes run in /bin/sh with the folder unquoted
(-I$(WORK)/build), so the shell's own characters break them too: a player's Echoes of Wisdom folder
".../TLOZ-EOWISDM-(EUR)-NSwiTcH-[BASE]-NSP-(eShop)-Ziperto/build/eow" stopped at the first compile with "syntax error near
unexpected token `('" (2026-12-14, report 42). A folder with any such character is handed over as a link without one in
the temporary folder; the build's files still land in the work folder. Every port's `make ... WORK=` goes through this
one copy (tests/test_make_path.py); standard library only, so any build script can import it."""
import hashlib
import tempfile
from pathlib import Path

# The ASCII characters make and the shell its recipes run in both take as they are; everything else ASCII (space, tab,
# ( ) [ ] { } < > | & ; ' " ` $ \ * ? ! # ~ % : = , ^) means something to one of them. Letters of other scripts are
# bytes of 0x80 and up to both, as in "/Volumes/T7/旷野之息/build/botw".
SAFE = frozenset('abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/._+@-')


def unsafe(path):
    """The characters of path that make or the shell take for something else, each once ('' when there is none)."""
    return ''.join(sorted({c for c in str(path) if c < '\x80' and c not in SAFE}))


def make_path(work, game):
    """work itself when make and the shell can take its path as it is, else <temporary folder>/<game>-work-<12 hex of
    its real path>, a link to it. ValueError when the temporary folder has such a character too, or something else
    already has the link's name."""
    work = Path(work)
    if not unsafe(work):
        return work
    real = work.resolve()
    alias = Path(tempfile.gettempdir()) / f'{game}-work-{hashlib.sha256(str(real).encode()).hexdigest()[:12]}'
    if unsafe(alias):
        raise ValueError(f'the work folder {work} has {unsafe(work)!r}, which make cannot pass on, and the temporary '
                         f'folder {alias.parent} has {unsafe(alias)!r} too: set TMPDIR to a folder without them')
    for _ in range(2):
        if alias.is_symlink():
            if alias.resolve() == real:
                return alias
            alias.unlink()   # a link of ours, left pointing at a folder that has since moved
        elif alias.exists():
            raise ValueError(f'{alias} is in the way of the work folder\'s link: remove it, or set TMPDIR elsewhere')
        try:
            alias.symlink_to(real, target_is_directory=True)
            return alias
        except FileExistsError:   # another build of the same folder made it meanwhile: check what is there now
            continue
    raise ValueError(f'could not make {alias}, a link to the work folder {real}')
