"""The start check of a game's data image when the file changes while it is hashed (2026-12-15: two players' first starts
ended with "RomFS changed during verification" / "add-on content changed during verification" though the SHA-256 was right).

Touched attributes (only the status time moves) do not stop the game; a file written to is hashed again, and only one that
keeps changing stops it, with what changed in the log (shared/runtime/image_steady.h). Built with every game's own romfs.c
and aoc_romfs.c, as tests/test_file_handles.py does."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_file_handles as handles   # noqa: E402  (the list of runtimes and the build with stubs)

ROOT, GAMES = handles.ROOT, handles.GAMES
SHA = 'f0b21bf007b642ee3fcfaaa207ceeec9e5d57f74d6cc7d1d63c2d7d200994048'   # of test_image_steady.c's BYTES
SOURCES = ('games/*/runtime/*.c', 'shared/runtime/*.c')


def check(job):
    kind, name, game_folder, defines = job
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        generated, images = folder / 'generated', folder / 'images'
        generated.mkdir()
        images.mkdir()
        for header, text in handles.GENERATED.items():
            (generated / header).write_text(text.replace('ROMFS_IMAGE_SHA256 ""', f'ROMFS_IMAGE_SHA256 "{SHA}"'))
        flags = [*defines, *handles.includes(game_folder), f'-I{generated}']
        source = game_folder / 'runtime' / ('aoc_romfs.c' if kind == 'add-on' else 'romfs.c')
        extra = [f'-DHANDLE_SOURCE="{source}"', *(['-DTEST_AOC=1'] if kind == 'add-on' else [])]
        if kind == 'romfs':   # some read the SHA-256 from a file at the start, some have it compiled in
            text = handles.run([handles.compiler(), '-E', *flags, source]).stdout
            if 'romfs_image_sha256' in text:
                extra.append('-DTEST_SHA_VARIABLE=1')
        exe, problem = handles.build(folder, 'test', [(ROOT / 'tests/test_image_steady.c', extra)], flags,
                                     ['-framework', 'CoreFoundation'])
        if not exe:
            return f'{kind} {name}: {problem}'
        ran = handles.run([exe, images], timeout=60)
        if ran.returncode or 'pass:' not in ran.stdout:
            return f'{kind} {name}: exit {ran.returncode}: {(ran.stdout + ran.stderr)[-2000:]}'
    return ''


class ImageSteady(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not handles.compiler():
            raise unittest.SkipTest('A C compiler is required')

    def run_jobs(self, jobs):
        self.assertTrue(jobs)
        with ThreadPoolExecutor(max_workers=4) as pool:
            problems = [p for p in pool.map(check, jobs) if p]
        self.assertEqual(problems, [], '\n\n'.join(problems))

    def test_romfs_in_every_game(self):
        self.run_jobs([('romfs', name, folder, defines) for name, folder, defines in handles.runtimes()])

    def test_add_on_content(self):
        self.run_jobs([('add-on', name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *handles.TOTK_GAMES[name]])
                       for name in handles.ADD_ON_GAMES])

    def test_every_check_goes_through_the_shared_one(self):
        """"... changed during verification" follows image_steady() in every copy; the images in parts (iOS) compare their
        own records, which leave the status time out."""
        stops = 0
        for pattern in SOURCES:
            for path in ROOT.glob(pattern):
                if path.is_symlink():
                    continue
                for line in path.read_text(encoding='utf-8').splitlines():
                    if 'changed during verification' in line and 'chunk_proofs(after)' not in line and not re.match(r'\s+install never', line):
                        stops += 1
                        self.assertIn('need(steady', line, path)
        self.assertGreaterEqual(stops, 17)


if __name__ == '__main__':
    unittest.main()
