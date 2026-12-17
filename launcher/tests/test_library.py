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

    def test_an_update_needs_no_network(self):
        """PR #2589 put a GitHub comparison in front of the express update: no update where GitHub cannot be reached (most
        players are in China), nor for an App of the same commit. The button starts the update itself."""
        home = (SRC/'HomePage.swift').read_text()
        self.assertIn('Button { model.update(app) } label: { Text(T.updateButton(app.kind))', home)
        for source in SRC.glob('*.swift'):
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
