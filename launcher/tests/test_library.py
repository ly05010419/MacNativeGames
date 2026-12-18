"""Exercise the Mac shelf with the same catalog as the production window."""
import runpy
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'Sources/MNGBuilder'


class LibraryTests(unittest.TestCase):
    def test_readme_snapshot(self):
        generate = runpy.run_path(str(ROOT/'generate_support.py'))['generate']
        self.assertEqual((SRC/'SupportData.swift').read_text(), generate())

    @unittest.skipUnless(shutil.which('swiftc'), 'needs Swift')
    def test_filters_and_builds(self):
        with tempfile.TemporaryDirectory() as tmp:
            main = Path(tmp)/'main.swift'
            main.write_text(r'''
import Foundation
enum T {}
let head = "abcdef0123456789abcdef0123456789abcdef01"
precondition(GameRevision.same("abcdef0", head))
precondition(GameRevision.same(head, "abcdef01"))
precondition(!GameRevision.same(head, "abcdeff"))
precondition(!GameRevision.same("", head))
precondition(!GameRevision.valid("abc1234/other"))
let file = GameRevision.Comparison.FileChange(filename: "games/totk2/scene.c", previous_filename: nil)
let comparison = GameRevision.Comparison(status: "ahead", total_commits: 1, commits: [], files: [file])
precondition(comparison.summary(for: "tk2").contains("scene.c"))
precondition(!comparison.summary(for: "bw2").contains("scene.c"))
let keys = GameCatalog.all
let ids = Set(SupportEntry.all.map(\.id))
precondition(ids.count == SupportEntry.all.count && ids.isSuperset(of: keys))
let installed: Set<String> = ["tk2"]
precondition(ShelfFilter.all.games(keys, installed: installed, matching: "") == keys)
precondition(ShelfFilter.installed.games(keys, installed: installed, matching: "王国之泪") == ["tk2"])
precondition(ShelfFilter.missing.games(keys, installed: installed, matching: "TEARS") == ["totk"])
precondition(ShelfFilter.installed.games(keys, installed: [], matching: "").isEmpty)
precondition(ShelfFilter.all.games(keys, installed: [], matching: "王泪 ns2") == ["tk2"])
precondition(ShelfFilter.all.games(keys, installed: [], matching: "pokemon").contains("pkp"))
''')
            binary = Path(tmp)/'test'
            subprocess.run(['swiftc', '-swift-version', '5', SRC/'GameStrings.swift', SRC/'LibraryModel.swift',
                            SRC/'SupportData.swift', main, '-o', binary], check=True)
            subprocess.run([binary], check=True)

    def test_express_update_is_offline_by_default(self):
        home = (SRC/'HomePage.swift').read_text()
        settings = (SRC/'UsageStats.swift').read_text()
        default = '@AppStorage(GameRevision.checkBeforeUpdateKey) private var checkBeforeUpdate = false'
        self.assertIn(default, settings)
        self.assertIn(default, home[home.index('struct GameActions:'):])
        self.assertIn('Text(T.s("Express update", "极速更新")).tag(false)', settings)
        self.assertIn('Text(T.s("Check for updates", "检查更新")).tag(true)', settings)
        opt_in = home.index('case "express" where checkBeforeUpdate, "fast" where checkBeforeUpdate:')
        direct = home.index('case "express", "fast":', opt_in)
        self.assertIn('GameUpdateButton(', home[opt_in:direct])
        self.assertEqual(home.count('GameUpdateButton('), 1)
        self.assertIn('Button { model.update(app) } label: { Text(T.updateButton(app.kind))', home[direct:])
        checking = (SRC/'GameUpdate.swift').read_text()
        self.assertIn('Button { checking = true }', checking)
        self.assertLess(checking.index('guard checking else { return }'), checking.index('try await GameRevision.fetch'))
        for source in SRC.glob('*.swift'):
            if source.name != 'GameUpdate.swift':
                self.assertNotIn('api.github.com', source.read_text(), source.name)

    @unittest.skipUnless(shutil.which('swiftc'), 'needs Swift')
    def test_tiled_geometry(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = (SRC/'CoverFlow.swift').read_text()
            geometry = source[source.index('struct CoverFlowGeometry {'):source.index('/// The boxes for one position')]
            main = Path(tmp)/'main.swift'
            main.write_text('import SwiftUI\nimport QuartzCore\n' + geometry + r'''
for (count, width, tiled) in [(1,590,true),(2,590,true),(4,590,true),(4,1200,true),
                              (5,1200,false),(5,1400,true),(28,1600,false)] {
    for index in 0..<count {
        let g = CoverFlowGeometry(count: count, size: 375, width: CGFloat(width), height: 550, position: Double(index))
        precondition(g.tiled == tiled)
        precondition(g.cover(at:g.backCenter) == index)
        guard tiled else { continue }
        var right: CGFloat = 0
        for i in 0..<count {
            let q = g.frontQuad(i)
            precondition(q[0].x > right && q[1].x < g.width)
            precondition(abs(q[0].y - q[1].y) < 0.01)
            let middle = CGPoint(x:(q[0].x + q[2].x)/2, y:(q[0].y + q[2].y)/2)
            precondition(g.cover(at:middle) == i)
            right = q[1].x
        }
    }
}
''')
            binary = Path(tmp)/'geometry'
            subprocess.run(['swiftc', '-swift-version', '5', SRC/'CaseAmounts.swift', main, '-o', binary], check=True)
            subprocess.run([binary], check=True)
