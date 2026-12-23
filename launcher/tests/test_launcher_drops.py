"""Files dropped on the window (DropAreas.swift, built as it is and dragged over without a mouse). A code update is taken
wherever it lands, for players whose network does not reach the addresses (user 2026-12-22: "以后更新 我们只更新代码"); a
game's files are the Build page's area's, which the window's own drop must not take from it."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from _repos import MAC

SWIFT = MAC / 'Sources/MNGBuilder'
MAIN = r'''
import AppKit
import SwiftUI

/// A drag of files over a window, as AppKit tells a view of it.
final class Drag: NSObject, NSDraggingInfo {
    let draggingPasteboard = NSPasteboard(name: .drag)
    let draggingLocation: NSPoint
    let draggingDestinationWindow: NSWindow?
    init(_ files: [URL], over window: NSWindow, at point: NSPoint) {
        draggingDestinationWindow = window; draggingLocation = point
        super.init()
        draggingPasteboard.clearContents()
        draggingPasteboard.writeObjects(files as [NSURL])
    }
    var draggingSourceOperationMask: NSDragOperation { [.copy, .generic, .move, .link] }
    var draggedImageLocation: NSPoint { draggingLocation }
    var draggedImage: NSImage? { nil }
    var draggingSource: Any? { nil }
    var draggingSequenceNumber: Int { 1 }
    var draggingFormation = NSDraggingFormation.default
    var animatesToDestination = false
    var numberOfValidItemsForDrop = 1
    var springLoadingHighlight: NSSpringLoadingHighlight { .none }
    func slideDraggedImage(to screenPoint: NSPoint) {}
    func resetSpringLoading() {}
    func enumerateDraggingItems(options: NSDraggingItemEnumerationOptions, for view: NSView?, classes: [AnyClass],
                                searchOptions: [NSPasteboard.ReadingOptionKey: Any],
                                using block: @escaping (NSDraggingItem, Int, UnsafeMutablePointer<ObjCBool>) -> Void) {}
}

var code: [String] = [], game: [String] = []

/// The window's shape (App.swift, GameStep): the area with nothing above and below it, the button over the corner.
struct Page: View {
    var body: some View {
        VStack(spacing: 0) {
            Color.gray.frame(height: 100)
            DropZone(hint: "games", button: "choose", directories: true, busy: false) { game += $0.map(\.lastPathComponent) }
                .frame(height: 200)
            Color.gray.frame(height: 100)
        }
        .frame(width: 400, height: 400)
        .overlay(alignment: .bottomTrailing) { Button("notes") {} }
        .onDrop(of: [.fileURL], delegate: CodeFileDrop { code.append($0.lastPathComponent) })
    }
}

func targets(_ v: NSView) -> [NSView] { (v.registeredDraggedTypes.isEmpty ? [] : [v]) + v.subviews.flatMap(targets) }

let app = NSApplication.shared
app.setActivationPolicy(.prohibited)
let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 400, height: 400), styleMask: [.borderless], backing: .buffered, defer: false)
let host = NSHostingView(rootView: Page())
window.contentView = host
host.layoutSubtreeIfNeeded()
RunLoop.main.run(until: Date().addingTimeInterval(0.3))

let files = CommandLine.arguments.dropFirst().map { URL(fileURLWithPath: $0) }
for (name, dragged) in [("code", [files[0]]), ("game", [files[1]]), ("both", files)] {
    for (place, y) in [("window", 350.0), ("area", 200.0)] {
        code = []; game = []
        let drag = Drag(dragged, over: window, at: NSPoint(x: 200, y: y))
        // the frontmost view there that takes drags, as AppKit chooses it
        let view = targets(host).last { $0.bounds.contains($0.convert(drag.draggingLocation, from: nil)) }!
        _ = view.draggingEntered(drag)
        let offered = view.draggingUpdated(drag) != []   // the pointer shows that it can be dropped here
        let taken = offered && view.prepareForDragOperation(drag) && view.performDragOperation(drag)
        if taken { view.concludeDragOperation(drag) } else { view.draggingExited(drag) }
        RunLoop.main.run(until: Date().addingTimeInterval(0.3))   // the area is given its files a moment later
        print(name, place, offered, taken, code.joined(separator: ","), game.sorted().joined(separator: ","), separator: "|")
    }
}
'''


class Drops(unittest.TestCase):
    def test_a_code_update_lands_anywhere_and_a_games_files_only_on_their_area(self):
        swiftc = shutil.which('swiftc')
        if not swiftc:
            raise unittest.SkipTest('no swiftc on this Mac')
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            (folder / 'main.swift').write_text(MAIN)
            built = subprocess.run([swiftc, '-swift-version', '5', '-o', str(folder / 'drag'), str(SWIFT / 'DropAreas.swift'),
                                    str(SWIFT / 'CodeNews.swift'), str(folder / 'main.swift')], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            files = [folder / 'MNG-Code-5.mngcode', folder / 'game.xci']
            for file in files:
                file.touch()
            done = subprocess.run([str(folder / 'drag'), *map(str, files)], capture_output=True, text=True, timeout=60)
        said = {tuple(line.split('|')[:2]): line.split('|')[2:] for line in done.stdout.splitlines()}
        code, game = 'MNG-Code-5.mngcode', 'game.xci'
        self.assertEqual(said, {
            ('code', 'window'): ['true', 'true', code, ''],
            ('code', 'area'): ['true', 'true', '', code],   # Model.add takes it out: withoutCode (test_launcher_code_window.py)
            ('game', 'window'): ['false', 'false', '', ''],
            ('game', 'area'): ['true', 'true', '', game],
            ('both', 'window'): ['true', 'true', code, ''],
            ('both', 'area'): ['true', 'true', '', f'{code},{game}'],
        }, done.stderr)


if __name__ == '__main__':
    unittest.main()
