"""MNG Launcher: Apple's Metal HUD cannot end it (MetalHud.swift).

A player who shows the HUD over every program had the Launcher end three times on 2026-12-23 (website crash reports 1447,
1509, 1513): the HUD calls through nil when the view that drew is no longer in a window. The program below draws into such
a view with the HUD asked for, as on that Mac, after the Launcher's own function; without it the program ends with signal
11 on macOS 27.2.1 ("as it was")."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
import unittest

from _repos import MAC  # noqa: E402  (launcher/)
SOURCES = MAC / 'Sources/MNGBuilder'
PROGRAM = '''
import AppKit
import Metal
import QuartzCore

if CommandLine.arguments.last != "as it was" { MetalHud.stayOff() }
final class Drawn: NSView { override func makeBackingLayer() -> CALayer { CAMetalLayer() } }
NSApplication.shared.setActivationPolicy(.prohibited)
guard let device = MTLCreateSystemDefaultDevice(), let queue = device.makeCommandQueue() else { print("no Metal"); exit(0) }
let view = Drawn(frame: NSRect(x: 0, y: 0, width: 64, height: 64))
view.wantsLayer = true
let layer = view.layer as! CAMetalLayer
layer.device = device
layer.drawableSize = CGSize(width: 64, height: 64)
for _ in 0..<120 {
    autoreleasepool {
        guard let drawable = layer.nextDrawable(), let commands = queue.makeCommandBuffer() else { return }
        let pass = MTLRenderPassDescriptor()
        pass.colorAttachments[0].texture = drawable.texture
        pass.colorAttachments[0].loadAction = .clear
        pass.colorAttachments[0].storeAction = .store
        commands.makeRenderCommandEncoder(descriptor: pass)?.endEncoding()
        commands.present(drawable)
        commands.commit()
    }
    CFRunLoopRunInMode(.defaultMode, 0.004, false)
}
print("drawn")
'''


class MetalHud(unittest.TestCase):
    def test_it_is_the_first_thing_the_launcher_does(self):
        main = re.search(r'static func main\(\) \{\n\s*([^\n]*)', (SOURCES / 'App.swift').read_text())
        self.assertTrue(main and main.group(1).startswith('MetalHud.stayOff()'), main and main.group(1))

    @unittest.skipUnless(sys.platform == 'darwin', 'needs macOS')
    def test_a_view_that_left_its_window_draws_on(self):
        with tempfile.TemporaryDirectory() as folder:
            main, program = Path(folder) / 'main.swift', Path(folder) / 'drawn'
            main.write_text(PROGRAM)
            subprocess.run(['xcrun', 'swiftc', '-O', str(SOURCES / 'MetalHud.swift'), str(main), '-o', str(program)], check=True)
            ran = subprocess.run([str(program)], env={**os.environ, 'MTL_HUD_ENABLED': '1'}, capture_output=True, text=True, timeout=60)
        self.assertEqual(ran.returncode, 0, ran.stderr[-600:])
        self.assertIn(ran.stdout.strip(), ('drawn', 'no Metal'))


if __name__ == '__main__':
    unittest.main()
