"""Which code each game's app is made of, so MNG Launcher offers an update only where there is new code.

A code update (launcher/code_updates.py; user 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用") is one commit for
every game, but most commits change some of them only: of 164 of the last month's commits 30 change no game and 107 some.
The Express Update button is blue only when it brings something (user 2026-12-08: "只有需要更新的时候 显示蓝色"), so the code
a Launcher runs says of every game which code it is:

    python3 tools/game_code.py [commit]   the record (launcher/make_app.py puts it into the source archive as FILE)

{'schema', 'commit', 'number' (the commits up to it: a later code has a higher one), 'time', 'games': {game: digest}}. Two
codes with one digest for a game make the same app of it. tools/builder_jobs/installed.py compares the digest of the code an
app was made with to the newest one's.

What counts for a game: the files of the games/ folders its build reads (tools/builder_jobs/repo.py GAME_FOLDERS), what
the links in them lead to (a game links every shared/ file it compiles), and every file outside games/ that no game links
(build_app.py, tools/deps …), which counts for all. Not what makes no app: documents, tests, the iPhone / iPad parts, the
Launcher's window and its jobs. When in doubt a file counts: an update too many costs minutes, one that is not offered is
a fix the player never gets. Python 3.9 safe."""
import collections
import hashlib
import json
import posixpath
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
SCHEMA = 1
FILE = '.mng-code.json'   # in the source archive a Launcher carries, and in every code update

# Never part of a game's app: top-level names, folders of any depth, and tools that only work on the repository or window
# (tests/test_game_code.py: no build names one of them). vendor/ holds the sources the checked-in translators were made of.
TOP = {'.claude', '.githooks', '.github', '.gitignore', 'LICENSE', 'Makefile', 'docs', 'launcher', 'tests',
       'vendor', 'windows_games'}
FOLDERS = {'tests', 'docs', 'ios', 'ios-arm64'}
TOOLS = ('tools/builder/', 'tools/builder_jobs/', 'tools/ui_pack/', 'tools/tkmm/', 'tools/game_code.py',
         'tools/game_test_startup.py', 'tools/gfx_matrix.py', 'tools/launcher_source.py', 'tools/mng.py',
         'tools/open_packages.py', 'tools/translator_changes.json')
BUILD_TOOLS = ('tools/builder/keyboard_layout.py',)   # of the window's tools, what builds read: scripts/make_button_icons.py
# The games whose own pages run the window's tools while playing (角色替换, 蓝图, 模型清晰度 …: `python -m tools.builder_jobs tab
# mods|saves` in the source folder the app records) or whose build does (the button icons, a mod's list of files), so a
# fix in those reaches the player with an update of the app
PAGE_GAMES = ('totk', 'tk2', 'botw', 'bw2', 'oot')
PAGE_TOOLS = ('tools/builder/', 'tools/tkmm/', 'tools/builder_jobs/__init__.py', 'tools/builder_jobs/tabs.py',
              'tools/builder_jobs/tab_mods.py', 'tools/builder_jobs/tab_saves.py', 'tools/builder_jobs/code_mods.py',
              'tools/builder_jobs/character_select.py', 'tools/builder_jobs/saves_blueprints.py', 'tools/builder_jobs/repo.py',
              'tools/builder_jobs/text.py')
LIST = 'assets/shader_list.tsv'   # a game's own shared shader list; the one in another game's folder is not read


def git(repo, *args, **kw):
    return subprocess.run(['git', '-C', str(repo), *args], capture_output=True, text=True, check=True, **kw).stdout


def makes_no_app(path):
    """A file no game's app is made of, whatever game."""
    parts = path.split('/')
    return path not in BUILD_TOOLS and (parts[0] in TOP or path.endswith('.md') or path.startswith(TOOLS)
                                        or bool(FOLDERS & set(parts[:-1])))


def tree(repo, commit):
    """{path: (mode, blob)} of a commit."""
    out = {}
    for line in git(repo, 'ls-tree', '-r', '-z', commit).split('\0'):
        if line:
            meta, path = line.split('\t', 1)
            mode, _, blob = meta.split()
            out[path] = (mode, blob)
    return out


def links(repo, files):
    """{path of a link: the path it names} of a tree."""
    found = sorted((path, blob) for path, (mode, blob) in files.items() if mode == '120000')
    if not found:
        return {}
    done = subprocess.run(['git', '-C', str(repo), 'cat-file', '--batch'], capture_output=True, check=True,
                          input='\n'.join(blob for _, blob in found).encode() + b'\n').stdout
    out, at = {}, 0
    for path, _ in found:
        end = done.index(b'\n', at)
        size = int(done[at:end].split()[2])
        target = done[end + 1:end + 1 + size].decode()
        out[path] = posixpath.normpath(posixpath.join(posixpath.dirname(path), target))
        at = end + 1 + size + 1
    return out


class Code:
    """One commit's files and who is made of them."""

    def __init__(self, repo=REPO, commit='HEAD'):
        self.repo, self.commit = repo, git(repo, 'rev-parse', '--verify', commit + '^{commit}').strip()
        self.files = tree(repo, self.commit)
        self.links = links(repo, self.files)
        self.folders = collections.defaultdict(list)   # a folder a link may name -> the files in it
        for path in self.files:
            for parent in _parents(path):
                self.folders[parent].append(path)
        self.linked = {path for start in self.links if start.startswith('games/') for path in self.behind(start)}

    def behind(self, start):
        """The files a link leads to, through links on the way (a game's header may be another game's link into shared/)."""
        out, todo, seen = set(), [self.links[start]], {start}
        while todo:
            at = todo.pop()
            if at in seen:
                continue
            seen.add(at)
            if at in self.links:
                out.add(at)
                todo.append(self.links[at])
            elif at in self.files:
                out.add(at)
            else:
                todo += self.folders.get(at, [])
        return out

    def of(self, game, games, folders):
        """The paths game's app is made of."""
        used = collections.Counter(folder for other in games for folder in folders[other])
        own = min(folders[game], key=lambda folder: used[folder])   # the folder that is its alone, with its shader list
        out = {path for path in self.files if not path.startswith('games/') and path not in self.linked and not makes_no_app(path)}
        for path in self.files:
            parts = path.split('/')
            if parts[0] != 'games' or parts[1] not in folders[game] or makes_no_app(path):
                continue
            if '/'.join(parts[2:]) == LIST and parts[1] != own:
                continue
            out.add(path)
            if path in self.links:
                out |= {behind for behind in self.behind(path) if not makes_no_app(behind)}
        if game in PAGE_GAMES:
            out |= {path for path in self.files if path.startswith(PAGE_TOOLS) and not path.endswith('.md')}
        return out

    def digest(self, paths):
        said = '\n'.join(f'{self.files[path][0]} {self.files[path][1]} {path}' for path in sorted(paths))
        return hashlib.sha256(said.encode()).hexdigest()[:16]


def _parents(path):
    while '/' in path:
        path = path.rsplit('/', 1)[0]
        yield path


def games_of(repo=REPO, commit='HEAD'):
    """{game: digest of the code its app is made of} for every game the Launcher builds."""
    sys.path.insert(0, str(REPO))
    from tools.builder_jobs.repo import GAME_FOLDERS, GAMES
    code = Code(repo, commit)
    return {game: code.digest(code.of(game, GAMES, GAME_FOLDERS)) for game in GAMES}


def record(repo=REPO, commit='HEAD'):
    if git(repo, 'rev-parse', '--is-shallow-repository').strip() == 'true':   # it would count the few commits it has
        raise ValueError(f'{repo} is a clone without the whole history, so its code has no number: git fetch --unshallow')
    full = git(repo, 'rev-parse', '--verify', commit + '^{commit}').strip()
    return {'schema': SCHEMA, 'commit': full, 'number': int(git(repo, 'rev-list', '--count', full)),
            'time': git(repo, 'show', '-s', '--format=%cI', full).strip(), 'games': games_of(repo, full)}


def read(source):
    """The record a source folder carries (FILE), or None: a checkout, or a Launcher older than code updates."""
    try:
        data = json.loads((Path(source) / FILE).read_text())
        if data['schema'] == SCHEMA and isinstance(data['commit'], str) and isinstance(data['games'], dict):
            return data
    except (OSError, ValueError, KeyError, TypeError):
        pass
    return None


if __name__ == '__main__':
    if len(sys.argv) > 2 or sys.argv[1:2] in (['-h'], ['--help']):
        sys.exit(__doc__)
    print(json.dumps(record(REPO, *(sys.argv[1:] or ['HEAD'])), indent=1))
