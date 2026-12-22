"""Photos a game saves (nn::album, the console's caps:su and caps:u services), in every game.

The library in a game's own files opens both services before it saves a photo and ends the game when one is missing. Until
2026-12-22 only two of the games had them (shared/runtime/album_service.c), so a photo ended the others: a player's report
840, Pokemon Violet. The photo becomes a PNG in ~/Pictures/<the app's name>. The newer libraries list the photos with commands
the services did not know either, and a game that wants to record a movie first asks whether there is room.

Each game's real ipc.c and album_service.c are built with that game's switches and asked in the library's own words.
macOS on Apple silicon with clang; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import plistlib
import re
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_file_handles import GAMES, GENERATED, game_define, includes  # noqa: E402
from test_play_report import games  # noqa: E402
from test_writeback_pool_end import MISSING, clang, stand_ins  # noqa: E402

HARNESS = Path(__file__).with_suffix('').parent / 'album_service.c'
NAME = "Fortune's Weave: A/B"   # an app's name with what cannot be in a file's name
FILED_UNDER = "Fortune's Weave AB"


def photograph(game):
    """(name, exit code, output) of saving two photos in that game."""
    name, folder, defines = game
    with tempfile.TemporaryDirectory() as out:
        out = Path(out)
        for header, text in GENERATED.items():
            (out / header).write_text(text)
        (out / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleName': NAME, 'CFBundleIdentifier': 'org.macnativegames.photos'}))
        switches = ['-std=gnu11', '-O0', '-w', *map(str, defines), *includes(folder), f'-I{out}', f"-I{folder / 'runtime'}"]
        objects = []
        for source in (HARNESS, folder / 'runtime/ipc.c', folder / 'runtime/album_service.c'):
            if not source.exists():
                return name, 1, f'{source.relative_to(GAMES)} is missing: this game cannot save a photo'
            objects.append(out / f'{len(objects)}.o')
            made = clang(*switches, '-c', source, '-o', objects[-1])
            if made.returncode:
                return name, made.returncode, f'{source.name}: {made.stderr[-1500:]}'
        libraries = [flag for f in ('CoreFoundation', 'CoreGraphics', 'ImageIO') for flag in ('-framework', f)]
        libraries += [f"-Wl,-sectcreate,__TEXT,__info_plist,{out / 'Info.plist'}"]
        exe = out / 'photos'
        missing = set(MISSING.findall(clang(*objects, *libraries, '-o', exe).stderr))
        (out / 'rest.s').write_text(stand_ins(missing, objects))   # the other parts of the runtime: they answer nothing
        clang('-c', out / 'rest.s', '-o', out / 'rest.o')
        linked = clang(*objects, out / 'rest.o', *libraries, '-o', exe)
        if linked.returncode:
            return name, linked.returncode, linked.stderr[-1500:]
        home = {**os.environ, 'HOME': str(out), 'PHOTOS': f'Pictures/{FILED_UNDER}'}
        home.pop('SSBU_PHOTO_DIR', None)
        ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60, env=home)
    return name, ran.returncode, ran.stdout + ran.stderr


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'needs macOS on Apple silicon')
class PhotosInEveryGame(unittest.TestCase):
    def test_two_photos(self):
        every = games() + [('mj2013', GAMES / 'mj2013', game_define('mj2013'))]
        self.assertEqual({folder.name for _, folder, _ in every}, {p.parent.parent.name for p in GAMES.glob('*/runtime/ipc.c')})
        photo = rf"photo {re.escape(FILED_UNDER)} \d{{4}}-\d\d-\d\d \d\d\.\d\d\.\d\d( 2)?\.png"
        with ThreadPoolExecutor(8) as pool:
            for name, code, output in pool.map(photograph, every):
                with self.subTest(game=name):
                    self.assertEqual(code, 0, output[-1500:])
                    self.assertEqual(len(re.findall(rf'(?m)^{photo}$', output)), 2, output[-1500:])
                    self.assertIn('not kept, answered as saved', output)   # the picture of another size
                    self.assertEqual(re.findall(r'list of (.*) \(command (\d+)\): none', output), [('extra movies', str(n)) for n in (102, *range(140, 149))])


if __name__ == '__main__':
    unittest.main()
