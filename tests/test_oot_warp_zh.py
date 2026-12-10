"""The 瞬移 page in Chinese (user 2026-12-08: "瞬移 要支持中文"): our own Chinese templates (games/oot/runtime/oot_warp_zh.h)
whose proper nouns are filled with the game's own Simplified Chinese names, taken from the player's RomFS when the App is
packaged (games/oot/scripts/make_place_names.py -> extracted/oot/place-names.json). No game text is in the repository:
only keys."""
import importlib.util
import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from local_paths import artifact

ROOT = Path(__file__).resolve().parents[1]
OOT = ROOT / 'games/oot/runtime'
SCRIPT = ROOT / 'games/oot/scripts/make_place_names.py'
APP_ROMFS = artifact('keep/apps/Ocarina of Time.app/Contents/Resources/totk/extracted/oot/romfs')   # tests/local_paths.py
PAIR = re.compile(r'\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\}')


def spots():
    """oot_warp_places.h: the areas (banc, title, adult, first, count) and the spot labels in order"""
    text = (OOT / 'oot_warp_places.h').read_text()
    areas = [(b, t, int(a), int(f), int(c)) for b, t, a, f, c in
             re.findall(r'\{"([A-Za-z0-9_]+)", "([^"]*)", ([01]), (\d+), (\d+)\}', text)]
    labels = re.findall(r'\{"([^"]*)", "[^"]*", \{', text)
    return areas, labels


def tables():
    text = (OOT / 'oot_warp_zh.h').read_text()
    spot_part, area_part = text.split('oot_warp_area_zh')
    return dict(PAIR.findall(spot_part.split('oot_warp_spot_zh')[-1])), dict(PAIR.findall(area_part))


def place_names():
    spec = importlib.util.spec_from_file_location('make_place_names', SCRIPT)
    module = importlib.util.module_from_spec(spec)
    sys.path.insert(0, str(SCRIPT.parent))
    spec.loader.exec_module(module)
    return module


class WarpChinese(unittest.TestCase):
    def test_every_spot_has_chinese(self):
        _, labels = spots()
        zh, _ = tables()
        self.assertEqual(set(labels) - set(zh), set())   # a new spot needs its Chinese
        self.assertEqual(set(zh) - set(labels), set())   # no Chinese for a spot that is gone

    def test_no_game_text_in_the_repository(self):
        # the game's names come from the player's RomFS; the templates hold keys and our own words only
        text = (OOT / 'oot_warp_zh.h').read_text()
        for name in ('科奇里森林', '海拉鲁平原', '时之神殿', '森之勋章', '科奇里翡翠', '丹培', '加侬多夫', '幻影沙漠', '卓拉'):
            self.assertNotIn(name, text)

    def test_each_area_names_a_place_and_its_spots_stay_apart(self):
        areas, labels = spots()
        zh, own = tables()
        keys = place_names().wanted_keys()
        for banc, title, adult, first, count in areas:
            place = re.sub(r'_(Child|Adult)$', '', banc)
            template = own.get(place, '{L:%s}' % place)
            for key in re.findall(r'\{([LPNE]:[A-Za-z0-9_]+)\}', template):
                self.assertIn(key, keys, banc)
            # spot names inside one area are told apart in Chinese as in English (a pop-up drops repeated titles)
            names = [zh[labels[s]] for s in range(first, first + count)]
            self.assertEqual(len(names), len(set(names)), f'{title}: {names}')

    def test_packaging_makes_and_carries_the_names(self):
        build = (ROOT / 'games/oot/build.py').read_text()
        self.assertIn("scripts/make_place_names.py','--romfs',tree/'extracted/oot/romfs'", build)
        self.assertIn("clone_file(place_names,data/'extracted/oot/place-names.json')", build)
        page = (OOT / 'warp_page.h').read_text()
        self.assertIn('@"extracted/oot/place-names.json"', page)
        self.assertIn('settings_warp_area_name(a)', page)
        self.assertIn('settings_warp_spot_name(s)', page)

    @unittest.skipUnless((APP_ROMFS / 'index.json').is_file(), "this Mac's Ocarina of Time App")
    def test_the_players_game_has_every_name(self):
        with tempfile.TemporaryDirectory() as work:
            out = Path(work) / 'place-names.json'
            run = subprocess.run([sys.executable, '-B', str(SCRIPT), '--romfs', str(APP_ROMFS), '--output', str(out)],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            names = json.loads(out.read_text())['names']
            self.assertEqual(sorted(names), place_names().wanted_keys(), run.stdout)
            self.assertTrue(all(n and not any(ord(c) < 0x20 for c in n) for n in names.values()))


if __name__ == '__main__':
    unittest.main()
