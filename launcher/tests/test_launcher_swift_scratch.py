"""The Swift build folder belongs to one copy of the package (2026-11-20): the folder the old worktree had used kept its
build plan, so make_app.py's swift build said "Build complete!" in 0.09 s, compiled none of MNG-Launcher's sources and
handed back the old worktree's program. make_app.own_scratch redoes the plan when the folder was used elsewhere."""
from pathlib import Path
import sys
import tempfile
import unittest

from _repos import PORTING as ROOT  # noqa: E402  (MacNativeGames)
sys.path.insert(0, str(ROOT))
from tools.builder_app import make_app  # noqa: E402


def used_folder(root, by):
    scratch = Path(root) / 'swift'
    release = scratch / 'arm64-apple-macosx/release'
    release.mkdir(parents=True)
    (release / 'MNGBuilder').write_text('old program')
    (scratch / 'release.yaml').write_text(f'{by}/Sources/MNGBuilder/App.swift\n')
    (scratch / 'build.db').write_text('db')
    (scratch / 'release').symlink_to('arm64-apple-macosx/release')
    (scratch / 'checkouts/SwiftTerm').mkdir(parents=True)
    return scratch


class SwiftScratch(unittest.TestCase):
    def test_a_folder_of_another_copy_is_replanned(self):
        with tempfile.TemporaryDirectory() as root:
            scratch = used_folder(root, '/somewhere/old-worktree/tools/builder_app')
            make_app.own_scratch(scratch)
            self.assertFalse((scratch / 'release.yaml').exists())
            self.assertFalse((scratch / 'build.db').exists())
            self.assertFalse((scratch / 'release').is_symlink())
            self.assertFalse((scratch / 'arm64-apple-macosx').exists())
            self.assertTrue((scratch / 'checkouts/SwiftTerm').is_dir())   # downloaded packages stay
            self.assertEqual((scratch / make_app.SCRATCH_SOURCE).read_text().strip(), str(make_app.HERE))

    def test_a_folder_of_another_recorded_copy_is_replanned(self):
        with tempfile.TemporaryDirectory() as root:
            scratch = used_folder(root, '/x')
            (scratch / make_app.SCRATCH_SOURCE).write_text('/somewhere/else\n')
            make_app.own_scratch(scratch)
            self.assertFalse((scratch / 'release.yaml').exists())

    def test_its_own_folder_is_kept(self):
        with tempfile.TemporaryDirectory() as root:
            scratch = used_folder(root, str(make_app.HERE))
            (scratch / make_app.SCRATCH_SOURCE).write_text(f'{make_app.HERE}\n')
            make_app.own_scratch(scratch)
            self.assertTrue((scratch / 'release.yaml').exists())
            self.assertTrue((scratch / 'arm64-apple-macosx/release/MNGBuilder').exists())

    def test_a_restart_that_moved_metal_is_replanned(self):
        # 2026-12-21: macOS mounts Xcode's Metal toolchain at a new path at every start; the plan of the build before the
        # restart named the old one: "unable to spawn process .../MetalToolchain-v27.3.47.0.B6Ox9o/.../metal"
        with tempfile.TemporaryDirectory() as root:
            scratch = Path(root) / 'swift'
            plan = scratch / 'out/Intermediates.noindex/XCBuildData'
            product = scratch / 'out/Products/Release/MNGBuilder'
            for folder in (plan, product.parent):
                folder.mkdir(parents=True)
            product.write_text('program')
            for metal, kept in (('/mnt/a/metal', False),   # a folder from before this was recorded
                                ('/mnt/a/metal', True), ('/mnt/b/metal', False), ('/mnt/b/metal', True), ('', True)):
                plan.mkdir(exist_ok=True)
                make_app.same_metal(scratch, metal)
                self.assertEqual(plan.is_dir(), kept, metal)
            self.assertTrue(product.is_file())   # what is built stays: only the plan is redone

    def test_binary_checks_the_folder_first(self):
        text = (Path(make_app.__file__)).read_text()
        body = text.split('def binary(scratch, add_on=None):', 1)[1]
        self.assertLess(body.index('same_metal(scratch, metal_compiler())'), body.index("'swift', 'build'"))
        # the package it builds (this folder, or a copy with an add-on) is the one the folder then records
        self.assertLess(body.index('here = package(scratch, add_on)'), body.index('own_scratch(scratch, here)'))
        self.assertLess(body.index('own_scratch(scratch, here)'), body.index("'swift', 'build'"))


if __name__ == '__main__':
    unittest.main()
