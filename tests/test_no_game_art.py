"""No game's picture is in this repository, in what a build fetches, or in a Launcher (user 2026-12-01: "开源部分 不要有侵权资源",
"封面用玩家自己的游戏文件", "生成原创图标"). Until then the Launcher fetched Nintendo's store key art into every app (also the
released one, with depth maps made from it) and three Switch 2 games pinned Nintendo's store image as their app icon,
which the released Launcher's offline store carried. Now a case shows its built app's icon, made from the player's own
game files, or is plain; a dump without Control data gets an original icon (its name on its colours).

Box covers (user 2026-12-02: "用 网上找图的 开源方案" → GameTDB): the Launcher downloads a case's cover from GameTDB on the
player's Mac, into the player's own cache; the source holds only GameTDB's ids, never a picture, and nothing of it goes
into the app. One Launcher file names GameTDB's picture server (CoverDownload.swift), with its test.

This fails on an address of Nintendo's image servers in a tracked file, GameTDB's picture server anywhere but those
files, a tracked image that is not the project's own artwork, a pinned app icon, a Launcher step that puts a cover or
depth map in the app, or an icon script that downloads."""
import re
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
# Nintendo's store and eShop image servers (a page link on nintendo.com is fine; a picture's address is not)
IMAGE_HOSTS = re.compile(r'assets\.nintendo\.com/image|[a-z0-9-]*img[a-z0-9-]*\.cdn\.nintendo\.net|img-eshop\.cdn\.nintendo\.net'
                         r'|fs-prod-cdn\.nintendo-europe\.com|images\.nintendo')
# GameTDB's picture server: only the Launcher file that downloads covers on the player's Mac, and the tests
GAMETDB_ART = re.compile(r'art\.gametdb\.com', re.I)
GAMETDB_FILES = {'launcher/Sources/MNGBuilder/CoverDownload.swift', 'launcher/tests/test_launcher_gametdb_covers.py',
                 'tests/test_no_game_art.py'}
IMAGE = re.compile(r'\.(jpe?g|png|webp|gif|icns|bmp|tga|dds|heic|avif|tiff?)$', re.I)
# the project's own artwork: its icon, the Launcher's icon, Red Alert 2's iOS icon (made for the port)
OWN_IMAGES = {'icon.png', 'launcher/Resources/AppIcon.png', 'windows_games/ra2/src/ios/AppIcon.png'}


def tracked():
    out = subprocess.run(['git', '-C', str(REPO), 'ls-files', '-z'], capture_output=True, check=True).stdout
    return [p for p in out.decode().split('\0') if p]


def untracked_launcher():
    """Files under launcher/ not committed yet (a new source fails before its commit)."""
    out = subprocess.run(['git', '-C', str(REPO), 'ls-files', '-z', '--others', '--exclude-standard', 'launcher'],
                         capture_output=True, check=True).stdout
    return [p for p in out.decode().split('\0') if p]


class NoGameArt(unittest.TestCase):
    def test_no_tracked_file_names_a_game_picture(self):
        hits = []
        for rel in tracked():
            path = REPO / rel
            if rel == 'tests/test_no_game_art.py' or not path.is_file() or path.stat().st_size > 4 << 20:
                continue
            if IMAGE_HOSTS.search(path.read_bytes().decode('utf-8', 'ignore')):
                hits.append(rel)
        self.assertEqual(hits, [])

    def test_only_the_cover_download_names_gametdbs_pictures(self):
        hits = []
        for rel in tracked() + untracked_launcher():
            path = REPO / rel
            if rel in GAMETDB_FILES or not path.is_file() or path.stat().st_size > 4 << 20:
                continue
            if GAMETDB_ART.search(path.read_bytes().decode('utf-8', 'ignore')):
                hits.append(rel)
        self.assertEqual(hits, [], 'covers are fetched by launcher/Sources/MNGBuilder/CoverDownload.swift only')
        self.assertIn('art.gametdb.com', (REPO / 'launcher/Sources/MNGBuilder/CoverDownload.swift').read_text())

    def test_no_game_picture_is_tracked(self):
        self.assertEqual(sorted(p for p in tracked() if IMAGE.search(p) and p not in OWN_IMAGES), [])

    def test_no_game_pins_a_store_icon(self):
        self.assertEqual(sorted(REPO.glob('games/*/assets/app-icon.json')), [])
        originals = sorted(p.parent.parent.name for p in REPO.glob('games/*/assets/app-icon-original.json'))
        self.assertEqual(originals, ['botw2', 'cp77', 'dkb', 'fefw', 'oot', 'pokopia', 'splr', 'totk2'])

    def test_the_icon_scripts_download_nothing(self):
        for script in ('games/totk/scripts/extract_app_icon.py', 'games/oot/scripts/extract_app_icon.py',
                       'games/fefw/scripts/extract_app_icon.py'):
            text = (REPO / script).read_text()
            self.assertIn('def original_icon(spec, output):', text, script)
            for word in ('curl', 'urllib', 'MNG_OFFLINE_STORE', 'source-spec', "source['url']"):
                self.assertNotIn(word, text, f'{script}: {word}')

    def test_no_launcher_carries_a_cover_or_depth_map(self):
        make = (REPO / 'launcher/make_app.py').read_text()
        for word in ('def official_covers', 'def depth_maps', 'def depth_model', "'Covers'", 'covers.json', '--export-depth'):
            self.assertNotIn(word, make, word)
        self.assertFalse((REPO / 'launcher/Resources/covers.json').exists())
        self.assertFalse(any((REPO / 'launcher/Sources/MNGBuilder').glob('OfficialCovers.swift')))
        self.assertNotIn('app-icon.json', (REPO / 'tools/deps/offline_pack.py').read_text())
        # GameTDB's covers are fetched by the running Launcher, never at packaging
        for word in ('gametdb', 'GameTDB', '.jpg', 'covers/'):
            self.assertNotIn(word, make, word)
        self.assertNotIn('gametdb', (REPO / 'tools/deps/offline_pack.py').read_text().lower())

    def test_the_check_finds_a_picture_address(self):
        for text in ('https://assets.nintendo.com/image/upload/store/software/switch2/70010000130792/da79',
                     'https://atum-img-lp1.cdn.nintendo.net/i/c/abc_1024'):
            self.assertTrue(IMAGE_HOSTS.search(text), text)
        self.assertFalse(IMAGE_HOSTS.search('https://www.nintendo.com/us/store/products/the-legend-of-zelda/'))
        self.assertTrue(GAMETDB_ART.search('https://art.gametdb.com/switch/coverM/US/AXN7A.jpg'))
        self.assertFalse(GAMETDB_ART.search('https://www.gametdb.com'))   # the link GameTDB asks for
        self.assertTrue(IMAGE.search('games/x/assets/box.JPG') and not IMAGE.search('games/x/README.md'))


if __name__ == '__main__':
    unittest.main()
