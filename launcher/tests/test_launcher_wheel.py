"""A mouse wheel over the game cases moves them, a notch a case (user 2026-12-17: "封面 可以用 滚轮控制 左右移动").
WheelSteps.swift, which turns wheel events into cases, built alone and run; and how CoverFlow.swift uses it."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parents[1]
SOURCE = HERE / 'Sources/MNGBuilder/WheelSteps.swift'
FLOW = HERE / 'Sources/MNGBuilder/CoverFlow.swift'
MAIN = '''
import Foundation
/// The steps events (across, down, fine, seconds) give, in order.
func run(_ events: [(Double, Double, Bool, Double)]) -> String {
    var wheel = WheelSteps()
    return events.map { String(wheel.step(across: $0.0, down: $0.1, fine: $0.2, at: $0.3)) }.joined(separator: " ")
}
print(run([(0, -1, false, 0)]))                                             // down: the next case
print(run([(0, 1, false, 0)]))                                              // up: the one before
print(run([(0, -0.1, false, 0)]))                                           // a slow notch counts whole
print(run([(0, -9, false, 0)]))                                             // an accelerated one is one case too
print(run([(0, -1, false, 0), (0, -1, false, 0.2), (0, -1, false, 0.4)]))   // a notch, a case
print(run([(0, -1, false, 0), (0, -1, false, 0.01), (0, -1, false, 0.05)])) // spun: no faster than the eye follows
print(run([(0, -1, false, 0), (0, 1, false, 0.01)]))                        // turned back: at once
print(run([(-2, 0, true, 0)]))                                              // a thumb wheel, to the right
print(run([(2, 0, true, 0)]))
print(run([(0, -5, true, 0), (0, -5, true, 0.05), (0, -20, true, 0.1), (0, -20, true, 0.15)]))  // smooth: by distance
print(run([(0, 0, false, 0)]))                                              // nothing turned
'''
EXPECTED = ['1', '-1', '1', '1', '1 1 1', '1 0 1', '1 -1', '1', '-1', '1 0 0 1', '0']


class Wheel(unittest.TestCase):
    def test_the_cases_a_wheel_moves(self):
        swiftc = shutil.which('swiftc')
        if not swiftc:
            raise unittest.SkipTest('no swiftc on this Mac')
        with tempfile.TemporaryDirectory() as tmp:
            main = Path(tmp) / 'main.swift'
            main.write_text(MAIN)
            built = subprocess.run([swiftc, '-swift-version', '5', '-o', str(Path(tmp) / 'w'), str(SOURCE), str(main)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            out = subprocess.run([str(Path(tmp) / 'w')], capture_output=True, text=True, check=True).stdout
        self.assertEqual(out.splitlines(), EXPECTED)

    def test_the_stage_takes_the_wheel_and_leaves_the_rest(self):
        flow = FLOW.read_text()
        # a wheel has no gesture phase, a trackpad or a Magic Mouse has one: their swipe keeps its own way
        self.assertIn('event.phase.isEmpty && event.momentumPhase.isEmpty', flow)
        # a list in a sheet over the stage keeps its wheel: the monitor sees every window's events
        self.assertIn('window.sheetParent != nil || window.attachedSheet != nil { return false }', flow)
        # only over the closed cases: an opened case and the page scroll as before
        self.assertIn('guard hovering, !flipped else { return false }', flow)


if __name__ == '__main__':
    unittest.main()
