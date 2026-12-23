"""MNG Launcher: a case's cover is downloaded from GameTDB on the player's Mac (user 2026-12-02: "用 网上找图的 开源方案" →
GameTDB), never carried in the repository or the app.

The rules are run for real: CoverDownload.swift (Foundation only) is built alone with a small program that answers
GameTDB's requests itself, so no request leaves this Mac. The table of ids (GameCatalog.gameTDB), its use by the cases
and the link GameTDB's FAQ asks for are read from the sources."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from _repos import MAC  # noqa: E402  (MacNativeGames/launcher)

SOURCES = MAC / 'Sources/MNGBuilder'
DOWNLOAD = SOURCES / 'CoverDownload.swift'

# The program run with CoverDownload.swift: each scenario prints one JSON line. `fake` answers by the address's
# region/type, records every address asked, and the cache folder is the one given on the command line.
PROGRAM = r'''
import Foundation

let root = URL(fileURLWithPath: CommandLine.arguments[1])
let jpeg = Data([0xFF, 0xD8, 0xFF, 0xE0, 1, 2, 3])
var out: [String: Any] = [:]

func ask(_ name: String, id: String = "AXN7A", chinese: Bool = false, now: Date = Date(),
         answer: @escaping (URL) -> CoverFetch) async -> (CoverCache, [String], CoverResult) {
    let cache = CoverCache(folder: root.appendingPathComponent(name))
    var asked: [String] = []
    let result = await GameTDB.download(id: id, chinese: chinese, cache: cache, now: now) { url in
        asked.append(url.absoluteString); return answer(url)
    }
    return (cache, asked, result)
}
func word(_ r: CoverResult) -> String {
    switch r { case .found: return "found"; case .missing: return "missing"; case .failed: return "failed" }
}
func files(_ c: CoverCache) -> [String] {
    ((try? FileManager.default.contentsOfDirectory(atPath: c.folder.path)) ?? []).sorted()
}
func age(_ file: URL, days: Double) {
    try? FileManager.default.setAttributes([.modificationDate: Date().addingTimeInterval(-days * 86400)],
                                           ofItemAtPath: file.path)
}

out["order_zh"] = GameTDB.urls(id: "AXN7A", chinese: true).map(\.absoluteString)
out["order_en"] = GameTDB.urls(id: "AXN7A", chinese: false).map(\.absoluteString)
out["bad_id"] = GameTDB.urls(id: "../x", chinese: false).count + GameTDB.urls(id: "axn7a", chinese: false).count

// found in the third place asked: written, nothing asked after it, not asked again
var (c, asked, r) = await ask("hit") { $0.path.contains("/JA/") ? .picture(jpeg) : .missing }
out["hit"] = ["result": word(r), "asked": asked.count, "files": files(c), "again": c.needsFetch("AXN7A"),
              "bytes": (try? Data(contentsOf: c.picture("AXN7A")))?.count ?? -1]
age(c.picture("AXN7A"), days: 31)
out["hit_after_31_days"] = ["again": c.needsFetch("AXN7A"), "still_shown": c.found("AXN7A") != nil]

// in no size or region: every address asked once, remembered 30 days
(c, asked, r) = await ask("miss") { _ in .missing }
out["miss"] = ["result": word(r), "asked": asked.count, "files": files(c), "again": c.needsFetch("AXN7A"),
               "again_in_31_days": c.needsFetch("AXN7A", now: Date().addingTimeInterval(31 * 86400))]

// no network: stops at the first failure, writes nothing, asked again (next launch)
(c, asked, r) = await ask("offline") { _ in .failed }
out["offline"] = ["result": word(r), "asked": asked.count, "files": files(c), "again": c.needsFetch("AXN7A")]

// a cover kept 31 days, GameTDB has none any more: the old one stays, "has none" remembered
(c, _, _) = await ask("stale") { _ in .picture(jpeg) }
age(c.picture("AXN7A"), days: 31)
(c, asked, r) = await ask("stale") { _ in .missing }
out["stale_then_missing"] = ["result": word(r), "files": files(c), "still_shown": c.found("AXN7A") != nil,
                             "again": c.needsFetch("AXN7A")]
// a new cover found later replaces it and drops the mark
(c, asked, r) = await ask("stale", now: Date().addingTimeInterval(31 * 86400)) { _ in .picture(jpeg + Data([9])) }
out["stale_then_found"] = ["result": word(r), "files": files(c),
                           "bytes": (try? Data(contentsOf: c.picture("AXN7A")))?.count ?? -1]

(c, asked, r) = await ask("bad", id: "../../x") { _ in .picture(jpeg) }
out["bad_id_download"] = ["result": word(r), "asked": asked.count, "files": files(c)]

func cls(_ status: Int, _ body: Data) -> String {
    switch GameTDB.classify(status: status, body: body) {
    case .picture: return "picture"; case .missing: return "missing"; case .failed: return "failed"
    }
}
out["classify"] = [
    "200_jpeg": cls(200, jpeg), "404": cls(404, Data()), "500": cls(500, Data()),
    "200_html": cls(200, Data("<html>login</html>".utf8)), "200_empty": cls(200, Data()),
    "200_too_big": cls(200, Data([0xFF, 0xD8, 0xFF]) + Data(count: 4 << 20)),
    "200_jpeg_4mb": cls(200, Data([0xFF, 0xD8, 0xFF]) + Data(count: (4 << 20) - 3)),
    "403": cls(403, jpeg),
]
let json = try! JSONSerialization.data(withJSONObject: out, options: [.sortedKeys])
print(String(data: json, encoding: .utf8)!)
'''


def swift_table():
    text = (SOURCES / 'GameStrings.swift').read_text()
    body = re.search(r'static let gameTDB: \[String: String\] = \[(.*?)\n    \]', text, re.S)
    assert body, 'GameCatalog.gameTDB not found in GameStrings.swift'
    code = '\n'.join(line.split('//')[0] for line in body.group(1).splitlines())
    return dict(re.findall(r'"(\w+)":\s*"([^"]*)"', code))


def catalog():
    """GameCatalog.all: its lines without their comments (which quote the user)."""
    text = (SOURCES / 'GameStrings.swift').read_text()
    body = text.split('static let all = [', 1)[1].split('\n    /// ', 1)[0]
    return re.findall(r'"(\w+)"', '\n'.join(line.split('//')[0] for line in body.splitlines()))


class GameTDBCoverRules(unittest.TestCase):
    """CoverDownload.swift's own rules, run (built alone with swiftc)."""

    @classmethod
    def setUpClass(cls):
        swiftc = shutil.which('swiftc')
        if not swiftc:
            raise unittest.SkipTest('no swiftc on this Mac')
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        (tmp / 'main.swift').write_text(PROGRAM)
        built = subprocess.run([swiftc, '-swift-version', '5', '-o', str(tmp / 'rules'), str(DOWNLOAD),
                                str(tmp / 'main.swift')], capture_output=True, text=True)
        if built.returncode:
            raise AssertionError('CoverDownload.swift does not build alone:\n' + built.stderr[-4000:])
        ran = subprocess.run([str(tmp / 'rules'), str(tmp / 'cache')], capture_output=True, text=True, timeout=60)
        if ran.returncode:
            raise AssertionError(ran.stderr[-4000:])
        cls.out = json.loads(ran.stdout)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_sizes_outer_regions_inner_by_language(self):
        base = 'https://art.gametdb.com/switch'
        zh = [f'{base}/{t}/{r}/AXN7A.jpg' for t in ('coverM', 'cover') for r in ('ZH', 'US', 'EN', 'JA')]
        en = [f'{base}/{t}/{r}/AXN7A.jpg' for t in ('coverM', 'cover') for r in ('US', 'EN', 'JA', 'ZH')]
        self.assertEqual(self.out['order_zh'], zh)
        self.assertEqual(self.out['order_en'], en)

    def test_only_gametdb_ids_make_addresses(self):
        self.assertEqual(self.out['bad_id'], 0)
        self.assertEqual(self.out['bad_id_download'], {'result': 'failed', 'asked': 0, 'files': []})

    def test_a_cover_found_is_kept_and_not_asked_again(self):
        self.assertEqual(self.out['hit'], {'result': 'found', 'asked': 3, 'files': ['AXN7A.jpg'], 'again': False,
                                           'bytes': 7})
        self.assertEqual(self.out['hit_after_31_days'], {'again': True, 'still_shown': True})

    def test_a_cover_gametdb_lacks_is_remembered_30_days(self):
        self.assertEqual(self.out['miss'], {'result': 'missing', 'asked': 8, 'files': ['AXN7A.missing'],
                                            'again': False, 'again_in_31_days': True})

    def test_a_failed_download_is_not_remembered(self):
        self.assertEqual(self.out['offline'], {'result': 'failed', 'asked': 1, 'files': [], 'again': True})

    def test_an_old_cover_stays_until_a_new_one_comes(self):
        self.assertEqual(self.out['stale_then_missing'], {'result': 'missing', 'files': ['AXN7A.jpg', 'AXN7A.missing'],
                                                          'still_shown': True, 'again': False})
        self.assertEqual(self.out['stale_then_found'], {'result': 'found', 'files': ['AXN7A.jpg'], 'bytes': 8})

    def test_only_a_jpeg_of_at_most_4_mb_is_a_cover(self):
        self.assertEqual(self.out['classify'], {
            '200_jpeg': 'picture', '404': 'missing', '500': 'failed', '200_html': 'failed', '200_empty': 'failed',
            '200_too_big': 'failed', '200_jpeg_4mb': 'picture', '403': 'failed'})


class GameTDBCoverSources(unittest.TestCase):
    def test_the_ids_live_in_one_place_for_catalog_games(self):
        table = swift_table()
        games = catalog()
        self.assertEqual(len(games), 31, games)   # 28 + ARK: Survival Evolved + Splatoon Raiders + Super Mario Party Jamboree (2026-12-21)
        self.assertTrue(table)
        self.assertEqual(sorted(set(table) - set(games)), [], 'every key is a GameCatalog game')
        for game, gid in table.items():
            self.assertRegex(gid, r'^[A-Z0-9]{5}$', game)
        for switch2 in ('oot', 'tk2', 'bw2', 'dkb', 'pkp', 'fefw', 'splr'):   # GameTDB has no Switch 2 game
            self.assertNotIn(switch2, table)
        # boxed releases only: an eShop entry's cover is GameTDB's eShop template, not a box (user 2026-12-02 on
        # Octopath Traveler 0's BPRWA: "这个图片 不行"); these are the eShop entries of games in the Launcher
        for game, eshop in {'ot0': 'BPRWA'}.items():
            self.assertNotIn(game, table)
            self.assertNotIn(eshop, table.values())
        defined = [p.name for p in SOURCES.rglob('*.swift') if re.search(r'\bgameTDB\s*:\s*\[', p.read_text())]
        self.assertEqual(defined, ['GameStrings.swift'])

    def test_one_file_names_the_picture_server(self):
        hits = sorted(str(p.relative_to(MAC)) for p in MAC.rglob('*')
                      if p.is_file() and '.build' not in p.parts and '__pycache__' not in p.parts
                      and 'art.gametdb.com' in p.read_bytes().decode('utf-8', 'ignore'))
        self.assertEqual(hits, ['Sources/MNGBuilder/CoverDownload.swift', 'tests/test_launcher_gametdb_covers.py'])

    def test_the_cases_ask_gametdb_first_then_the_icon(self):
        home = (SOURCES / 'HomePage.swift').read_text()
        self.assertIn('GameCovers.shared.path(game) ?? picturePath(of: app)', home)
        self.assertRegex(home, r'covers\.fetch\(CaseOrder\.outwards\(order')
        covers = (SOURCES / 'GameCovers.swift').read_text()
        self.assertIn('GameTDB.download(id: id, chinese: T.zh', covers)
        self.assertIn('@Published private(set) var arrived', covers)

    def test_the_user_agent_names_only_the_launcher(self):
        download = DOWNLOAD.read_text()
        self.assertIn('request.setValue("MNG-Launcher/\\(version)", forHTTPHeaderField: "User-Agent")', download)
        self.assertIn('URLSessionConfiguration.ephemeral', download)
        self.assertIn('timeoutInterval: timeout', download)
        self.assertRegex(download, r'static let timeout: TimeInterval = 15\b')

    def test_the_home_page_names_no_cover_source(self):
        # user 2026-12-04, of the "封面：GameTDB" line under the title: "都删掉 这个提示" (the public and the private Launcher)
        for name in ('HomePage.swift', 'Strings.swift'):
            text = (SOURCES / name).read_text()
            self.assertNotIn('coversCredit', text, name)
            self.assertNotIn('封面：GameTDB', text, name)


if __name__ == '__main__':
    unittest.main()
