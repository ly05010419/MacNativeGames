"""No game content in the repository, checked on every tracked file at every push and pull request (user 2026-12-07: "我也
担心侵权问题", after comparing Squadala!'s content guard, tools/check_content.py of daurosk/oot-remake-multiplayer: its
lists of game formats, names and folders and its 2 MB limit are taken as facts, the code is ours).

.githooks/pre-commit stops the same kinds of file at a commit, but only in a clone that turned it on; this test is what
a contributor's pull request meets in CI. It fails on:
- a game file: a container, key, save or Switch resource format (GAME_EXTENSIONS, GAME_NAMES), or a file in an
  extracted romfs/, exefs/, nand/ or keys/ folder (a mod's hand-written .pchtxt and notes are allowed there);
- a file larger than 2 MB that is not one we know: the shader lists (text, keys and states only), the prebuilt
  translators of tools/translator_changes.json, and BIG_FILES with why each may be big;
- sound, video or a font (none is ours yet: OWN_MEDIA); pictures are tests/test_no_game_art.py's;
- a path on the maintainer's own Mac (a home folder or one of its drives, kept here only as hashes, PRIVATE_WORDS):
  tests read those folders through tests/local_paths.py."""
import hashlib
import json
import re
import subprocess
import unittest
from pathlib import Path, PurePosixPath

REPO = Path(__file__).resolve().parents[1]
MAX_BYTES = 2 * 1024 * 1024

# Containers, keys, saves and the Switch's own resource formats (the union of Squadala!'s list and ours)
GAME_EXTENSIONS = {
    '.nsp', '.nsz', '.xci', '.xcz', '.nca', '.ncz', '.nso', '.nro', '.nup', '.tik', '.keys', '.npdm', '.sav',
    '.zs', '.pack', '.sarc', '.szs', '.blarc', '.bfres', '.bntx', '.bnsh', '.bwav', '.bars', '.bfsar', '.bfstm',
    '.bfwav', '.bflyt', '.bflan', '.bflim', '.msbt', '.bfevfl', '.ainb', '.bgyml', '.byml', '.rstb', '.bfttf',
    '.bfotf', '.webm',
}
GAME_NAMES = {'prod.keys', 'title.keys', 'dev.keys', 'main.npdm'}
GAME_FOLDERS = {'romfs', 'exefs', 'nand', 'keys'}
# What a mod keeps in its exefs/ folder by hand (games/alc/mods/1.0.1/60fps/exefs/*.pchtxt), as .githooks/pre-commit
PATCH_TEXT = {'.pchtxt', '.md'}

MEDIA = re.compile(r'\.(wav|mp3|ogg|opus|m4a|aac|flac|aiff?|mp4|m4v|mov|mkv|avi|ttf|otf|ttc|woff2?)$', re.I)
OWN_MEDIA = set()   # none: a sound, video or font of our own goes here with where it comes from

SHADER_LIST = re.compile(r'^games/[^/]+/assets/shader_list\.tsv$')
# Larger than 2 MB and ours, each with why
BIG_FILES = {
    'tools/tkmm/prebuilt/macos-arm64/tkmm_merge': 'the TKMM merge program (AGPL, its NOTICE.md; user 2026-12-05)',
    'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m': 'source: the Metal back end',
    'games/fefw/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m': "source: Fire Emblem's copy of the Metal back end",
    'games/ark/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m': "source: ARK: Survival Evolved's copy of the Metal back end",
    'shared/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m': "source: the ports' Metal back end, each game's lines behind GAME_<X> "
                                                    '(unification 2026-12-10)',
    'shared/third_party/d2r_gfx/gfx/nvn/hle_nvn.c': "source: the ports' NVN entry points, each game's lines behind GAME_<X> "
                                                    '(unification 2026-12-10)',
    'games/oot/assets/romfs-v131072.tsv.gz': "Ocarina of Time's RomFS index: path, size and a 16-digit hash per file, "
                                             'no file content (romfs_pin)',
    'games/cp77/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m': "source: Cyberpunk 2077's copy of the Metal back end",
}

# sha256 of the lowercase names of the maintainer's home folder and drives: never in a path in the repository
PRIVATE_WORDS = {
    '5266f1239b49ed77246057e1bce64431dbc1f5cc253aedd9d3fcbdad7ac804e9',
    '9ec428625fee9e42ef478cd1f83ce749d954f926029248eb2127bf94f12d8ebf',
    '15207dd902446be8bdf401523c98c4b415b04d9865e36d751694fd5b85604d9f',
    '1296392d6bd87e920071f138e775e6cb85febf21b73c5790b84620ba75f1da3c',
}
LOCAL_PATH = re.compile(rb'/(?:Users|Volumes)/([^/\s"\'`)<>]+)')
TEXT_LIMIT = 8 * 1024 * 1024   # larger text (the shader lists) holds keys only


def tracked():
    out = subprocess.run(['git', '-C', str(REPO), 'ls-files', '-z'], capture_output=True, check=True).stdout
    return [p for p in out.decode('utf-8', 'surrogateescape').split('\0') if p]


def game_file(path):
    """Why path is a game file, or None."""
    p = PurePosixPath(path)
    name, suffix = p.name.lower(), p.suffix.lower()
    if name in GAME_NAMES:
        return 'a key or game file'
    if suffix in GAME_EXTENSIONS:
        return f'a game file format ({suffix})'
    if any(part.lower() in GAME_FOLDERS for part in p.parts[:-1]) and suffix not in PATCH_TEXT:
        return 'in a romfs/exefs/nand/keys folder'
    return None


def translators():
    return set(json.loads((REPO / 'tools/translator_changes.json').read_text(encoding='utf-8'))['translators'])


def big_file(path, size, ledger):
    """Why a file over MAX_BYTES may not stay, or None when it is one we know."""
    if size <= MAX_BYTES or path in BIG_FILES or path in ledger:
        return None
    if SHADER_LIST.match(path):
        with open(REPO / path, 'rb') as f:
            return None if b'\0' not in f.read(1 << 20) else 'a shader list that is not text'
    return f'{size / 1048576:.1f} MB: add it to BIG_FILES with why, or keep it out of the repository'


def private_paths(data):
    """The local paths in data that name the maintainer's home folder or drives."""
    return sorted({m.group(0).decode('utf-8', 'replace') for m in LOCAL_PATH.finditer(data)
                   if hashlib.sha256(m.group(1).decode('utf-8', 'replace').lower().encode()).hexdigest() in PRIVATE_WORDS})


class NoGameContent(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = [p for p in tracked() if (REPO / p).is_file() and not (REPO / p).is_symlink()]

    def test_no_game_file_is_tracked(self):
        found = [f'{p}: {why}' for p in self.files if (why := game_file(p))]
        self.assertEqual(found, [], 'game files never go into this repository')

    def test_every_big_file_is_one_we_know(self):
        ledger = translators()
        found = [f'{p}: {why}' for p in self.files if (why := big_file(p, (REPO / p).stat().st_size, ledger))]
        self.assertEqual(found, [])

    def test_the_big_files_named_here_exist(self):
        self.assertEqual(sorted(p for p in BIG_FILES if not (REPO / p).is_file()), [], 'drop a line BIG_FILES no longer needs')

    def test_no_sound_video_or_font_but_our_own(self):
        self.assertEqual(sorted(p for p in self.files if MEDIA.search(p) and p not in OWN_MEDIA), [])

    def test_no_path_of_the_maintainers_mac(self):
        found = []
        for p in self.files:
            hits = private_paths(p.encode())
            if (REPO / p).stat().st_size <= TEXT_LIMIT:
                hits += private_paths((REPO / p).read_bytes())
            if hits:
                found.append(f'{p}: {", ".join(sorted(set(hits)))}')
        self.assertEqual(found, [], 'write a general path, or read the folder through tests/local_paths.py')


class TheChecksFindWhatTheyLookFor(unittest.TestCase):
    """Each check refuses what it is for, so a broken pattern cannot pass the tree silently."""

    def test_game_files(self):
        for path in ('games/x/assets/Pack/Bootup.pack.zs', 'mods/a/romfs/UI/Font/x.bfttf', 'dump/prod.keys',
                     'games/x/assets/Model/Link.bfres', 'games/x/exefs/main', 'x/main.npdm', 'saves/0/progress.sav',
                     'games/x/romfs/Movie/opening.webm', 'a/b.sarc', 'x/Message/en.msbt'):
            self.assertIsNotNone(game_file(path), path)
        for path in ('games/alc/mods/1.0.1/60fps/exefs/60fps.pchtxt', 'games/totk/runtime/romfs.c',
                     'games/oot/assets/romfs-v131072.tsv.gz', 'tests/test_pre_commit_hook.py'):
            self.assertIsNone(game_file(path), path)

    def test_big_files(self):
        ledger = translators()
        self.assertIsNotNone(big_file('games/x/assets/dump.bin', 3 * 1024 * 1024, ledger))
        self.assertIsNone(big_file('games/x/assets/dump.bin', MAX_BYTES, ledger))
        self.assertIsNone(big_file('games/totk/prebuilt/macos-arm64/totk_xlate', 9 << 20, ledger))
        self.assertIsNone(big_file('tools/tkmm/prebuilt/macos-arm64/tkmm_merge', 9 << 20, ledger))

    def test_media(self):
        for path in ('games/x/assets/title.wav', 'launcher/Resources/a.ttf', 'docs/demo.mp4'):
            self.assertRegex(path, MEDIA)

    def test_private_paths(self):
        self.assertEqual(private_paths(b'/Users/me/Games and /Volumes/Games/x and /Users/runner/work'), [])
        # a made-up word whose hash is added for the check, so the real names stay out of this file
        word = 'zz-private-check'
        PRIVATE_WORDS.add(hashlib.sha256(word.encode()).hexdigest())
        try:
            self.assertEqual(private_paths(f'cd /Volumes/{word.upper()}/build'.encode()), [f'/Volumes/{word.upper()}'])
            self.assertEqual(private_paths(f'"/Users/{word}/x"'.encode()), [f'/Users/{word}'])
        finally:
            PRIVATE_WORDS.discard(hashlib.sha256(word.encode()).hexdigest())


if __name__ == '__main__':
    unittest.main()
