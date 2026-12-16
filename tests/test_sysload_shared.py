"""The load line's core tiers are one file (2026-12-05, user: "修", then "能统一 就统一"): shared/.../totk_sysload.{c,h}
knows three CPU tiers (M6: S 2, P 4, E 6; sysload_kinds). The games that had their own older copy (only the old text order
differed) link to it; Tomodachi Life keeps its copy for its key-4 switch and must stay the shared file plus that switch.
Every game with a load line draws 85 characters on three tiers: its fps_overlay must take 96 and a 2560 px texture
(TMNT excepted: its import record pins its copies)."""
from pathlib import Path
import re
import unittest
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

ROOT = Path(__file__).resolve().parents[1]
NVN = 'third_party/d2r_gfx/gfx/nvn'
SHARED = ROOT / 'shared' / NVN
# Own copies on purpose: Tomodachi Life's key-4 switch; TMNT's files are pinned by SHA-256 in its import record
# (games/tmnt/third_party/tmnt-import.json, tests/test_provenance.py there), so it keeps the copy it imported.
KEPT = ('tomodachi', 'tmnt')


def row_games():
    row = next(line for line in game_text((ROOT / 'shared/README.md')).splitlines() if 'totk_sysload.{c,h}' in line)
    cell = row.split('|')[3]
    return [g.strip() for g in cell.split('(')[0].split(',') if g.strip()]


class SysloadShared(unittest.TestCase):
    def test_the_listed_games_link_to_the_shared_file(self):
        games = row_games()
        self.assertIn('kirby', games)
        for game in games:
            for name in ('totk_sysload.c', 'totk_sysload.h'):
                path = ROOT / 'games' / game / NVN / name
                self.assertTrue(path.is_symlink(), f'{game}/{name} is its own copy again: link it to shared/{NVN}/{name}')
                self.assertEqual(path.resolve(), (SHARED / name).resolve(), f'{game}/{name}')

    def test_no_other_older_copy_is_left(self):
        for path in sorted((ROOT / 'games').glob(f'*/{NVN}/totk_sysload.c')):
            if path.is_symlink() or path.parts[-6] in KEPT:
                continue
            self.fail(f'{path.relative_to(ROOT)}: an own copy; link it to the shared one (or say why it differs)')

    def test_tomodachi_is_the_shared_file_plus_its_key_4_switch(self):
        own = game_text((ROOT / 'games/tomodachi' / NVN / 'totk_sysload.c')).splitlines()
        shared = game_text((SHARED / 'totk_sysload.c')).splitlines()
        extra = [line for line in own if line not in shared]
        missing = [line for line in shared if line not in own]
        self.assertEqual(len(extra), 2, extra)
        self.assertTrue(any('fps_overlay.h' in line for line in extra) and any('totk_overlays_visible()' in line for line in extra), extra)
        self.assertEqual(missing, ['    return on;'])
        self.assertTrue(game_text((ROOT / 'games/tomodachi' / NVN / 'totk_sysload.h')) == game_text((SHARED / 'totk_sysload.h')))

    def test_every_load_line_fits_three_tiers(self):
        for sysload in sorted([*(ROOT / 'games').glob(f'*/{NVN}/totk_sysload.c'), SHARED / 'totk_sysload.c']):
            if sysload.parts[-6] == 'tmnt':
                continue                                    # pinned by its import record (above)
            folder = sysload.parent
            c, h = game_text((folder / 'fps_overlay.c')), game_text((folder / 'fps_overlay.h'))
            chars = int(re.search(r'MAX_CHARS = (\d+)', c).group(1))
            width = int(re.search(r'LOAD_OVERLAY_TEX_W = (\d+)', h).group(1))
            self.assertGreaterEqual(chars, 85 + 1, f'{folder}: 5x7 lines of {chars} characters cut the 12-core load line')
            self.assertGreaterEqual(width, (85 * 6 - 1 + 4) * 4, f'{folder}: a {width} px texture cuts it at scale 4')


if __name__ == '__main__':
    unittest.main()
