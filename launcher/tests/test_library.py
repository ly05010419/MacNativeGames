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
// Flat tiles and the shelf use the same selected height at the default window size.
func height(_ g: CoverFlowGeometry, _ i: Int) -> CGFloat {
    let q = g.frontQuad(i)
    return (q[2].y + q[3].y - q[0].y - q[1].y) / 2
}
let shelf = CoverFlowGeometry(count: 15, size: 375, width: 1232, height: 550, position: 2)
for count in [4, 5, 6, 9] {
    let rest = CoverFlowGeometry(count: count, size: 375, width: 1232, height: 550, position: 2)
    var hover = rest
    hover.pulls = CaseAmounts.one(1, of: count)
    precondition(abs(height(rest, 2) - height(shelf, 2)) < 1)
    precondition(abs(height(rest, 1) - height(shelf, 1)) < 3)
    precondition(abs(height(hover, 1) - height(rest, 2)) < 0.01)
    precondition(hover.frontQuad(2) == rest.frontQuad(2))
    precondition(hover.frontQuad(1)[1].x < hover.frontQuad(2)[0].x)
    var leaning = rest
    leaning.pointer = CGPoint(x: 0.8, y: 0.7)
    precondition(leaning.frontQuad(2) != rest.frontQuad(2))
    precondition(leaning.frontQuad(1) == rest.frontQuad(1))
    precondition(leaning.cover(at: rest.backCenter) == 2)
}
// A new search has no highlighted tile. A previous selection can shrink independently.
var results = CoverFlowGeometry(count: 4, size: 375, width: 1232, height: 550, position: 0)
results.hasSelection = false
precondition(!results.isSelectedTile(0))
precondition((1..<4).allSatisfy { height(results, $0) == height(results, 0) })
precondition(abs(results.frontQuad(0)[0].x - 88) < 2)
results.hasSelection = true
precondition(results.isSelectedTile(0) && !results.isSelectedTile(3))
precondition(!shelf.isSelectedTile(shelf.center))
let original = height(results, 0)
var switched = CoverFlowGeometry(count: 4, size: 375, width: 1232, height: 550, position: 3)
precondition(!switched.isSelectedTile(0) && switched.isSelectedTile(3))
switched.pulls = CaseAmounts.one(0, of: 4)
precondition(height(switched, 0) == original && height(switched, 3) == original)
switched.pulls.scale(by: 0.5)
precondition(height(switched, 0) < original && height(switched, 0) > height(switched, 1))
precondition(height(switched, 3) == original)
for start in 0...4 {
    let g = CoverFlowGeometry(count: 9, size: 375, width: 1232, height: 550, position: 0, rowStart: Double(start))
    precondition(g.center == 0)
    for column in 0..<5 {
        let point = CGPoint(x: 616 + (CGFloat(column) - 2) * g.pitch, y: g.backCenter.y)
        precondition(g.cover(at: point) == start + column)
    }
}
for (count, width, tiled) in [(1,590,true),(2,590,true),(4,590,true),(4,1200,true),
                              (6,590,true),(7,590,true),(5,1200,true),(8,1200,true),(9,1200,true),(9,1000,false),(8,1000,true),(8,1148,true),(9,1150,true),
                              (8,1267,true),(9,1232,true),(10,1400,false),(28,1600,false)] {
    for index in 0..<count {
        let g = CoverFlowGeometry(count: count, size: 375, width: CGFloat(width), height: 550, position: Double(index))
        precondition(g.tiled == tiled)
        precondition(g.cover(at:g.backCenter) == index)
        guard tiled else { continue }
        var right = -CGFloat.infinity
        var full = 0, partial = 0
        for i in 0..<count {
            let q = g.frontQuad(i)
            precondition(q[0].x > right)
            if q[0].x >= 0 && q[1].x <= g.width { full += 1 }
            else if q[1].x > 0 && q[0].x < g.width { partial += 1 }
            precondition(abs(q[0].y - q[1].y) < 0.01)
            let middle = CGPoint(x:(q[0].x + q[2].x)/2, y:(q[0].y + q[2].y)/2)
            precondition(g.cover(at:middle) == i)
            right = q[1].x
        }
        precondition(full == min(g.capacity, count))
        if count > g.capacity { precondition(partial > 0) }
    }
}
''')
            binary = Path(tmp)/'geometry'
            subprocess.run(['swiftc', '-swift-version', '5', SRC/'CaseAmounts.swift', main, '-o', binary], check=True)
            subprocess.run([binary], check=True)
