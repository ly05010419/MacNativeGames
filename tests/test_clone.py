"""build_app.clone / copy_tree: APFS clones made in one call (clonefile), never one program per file."""
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import build_app


class Clone(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.src = self.root / 'src'
        (self.src / 'sub').mkdir(parents=True)
        (self.src / 'a.metal').write_text('a')
        (self.src / 'sub/b.bin').write_bytes(b'b')
        (self.src / 'a.metal').chmod(0o640)

    def files(self, folder):
        return {str(p.relative_to(folder)): p.read_bytes() for p in folder.rglob('*') if p.is_file()}

    def test_folder_is_cloned_without_starting_programs(self):
        with patch.object(build_app.subprocess, 'run', side_effect=AssertionError('no program per file')):
            build_app.copy_tree(self.src, self.root / 'out/tree')
        self.assertEqual(self.files(self.root / 'out/tree'), self.files(self.src))
        self.assertEqual((self.root / 'out/tree/a.metal').stat().st_mode & 0o777, 0o640)

    def test_existing_folder_gets_the_files_one_by_one(self):
        out = self.root / 'out'; out.mkdir()
        (out / 'keep.txt').write_text('kept')
        build_app.copy_tree(self.src, out)
        self.assertEqual(self.files(out), {**self.files(self.src), 'keep.txt': b'kept'})

    def test_existing_file_is_replaced(self):
        dst = self.root / 'out/a.metal'; dst.parent.mkdir(); dst.write_text('old')
        build_app.clone(self.src / 'a.metal', dst)
        self.assertEqual(dst.read_text(), 'a')

    def test_copies_when_cloning_is_not_possible(self):
        with patch.object(build_app, 'clonefile', return_value=False):
            build_app.copy_tree(self.src, self.root / 'out')
            build_app.clone(self.src / 'a.metal', self.root / 'single/a.metal')
        self.assertEqual(self.files(self.root / 'out'), self.files(self.src))
        self.assertEqual((self.root / 'single/a.metal').read_text(), 'a')

    def test_an_empty_folder_is_copied_too_without_cloning(self):
        # ShaderData's shader-libs on a Mac without Metal's compiler; the app links to it, and codesign --verify --strict
        # refuses an app with a link that leads nowhere (HFS+ disks, 2026-12-15)
        (self.src / 'sub/shader-libs').mkdir()
        with patch.object(build_app, 'clonefile', return_value=False):
            build_app.copy_tree(self.src, self.root / 'out')
        self.assertTrue((self.root / 'out/sub/shader-libs').is_dir())

    def test_a_link_stays_a_link_without_cloning(self):
        """As a clone of the folder keeps it. An app opens its game image and its startup shaders through links: an express
        update on a disk that cannot clone copied the image again in place of its link and left the shaders' out."""
        (self.src / 'sub/image').symlink_to('b.bin')
        (self.src / 'seed').symlink_to('sub')
        (self.src / 'nowhere').symlink_to('gone')
        for existing in (False, True):
            with self.subTest(existing=existing):
                out = self.root / f'out-{existing}'
                if existing:   # merged into a folder that is there, file by file on every disk
                    (out / 'sub').mkdir(parents=True)
                    (out / 'sub/image').write_text('an older copy')
                with patch.object(build_app, 'clonefile', return_value=False):
                    build_app.copy_tree(self.src, out)
                self.assertEqual({n: (out / n).readlink().as_posix() for n in ('sub/image', 'seed', 'nowhere')},
                                 {'sub/image': 'b.bin', 'seed': 'sub', 'nowhere': 'gone'})
                self.assertEqual((out / 'seed/image').read_bytes(), b'b')

    def test_an_app_without_shader_libraries_verifies_without_cloning(self):
        bundle = self.root / 'ShaderData-v0.bundle'
        for name in build_app.SHADER_DATA:
            (bundle / 'Contents/Resources' / name).mkdir(parents=True)
        (bundle / 'Contents/Resources/shader-seed/a.metal').write_text('a')
        (bundle / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(CFBundleIdentifier='org.test.shaders', CFBundlePackageType='BNDL')))
        subprocess.run(['codesign', '--force', '--sign', '-', bundle], check=True, capture_output=True)   # nested: not the app
        app = self.root / 'Game.app'
        (app / 'Contents/MacOS').mkdir(parents=True)
        shutil.copy('/usr/bin/true', app / 'Contents/MacOS/Game')
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps(dict(CFBundleExecutable='Game', CFBundleIdentifier='org.test.game',
                                                                     CFBundlePackageType='APPL')))
        with patch.object(build_app, 'clonefile', return_value=False):
            build_app.place_shader_bundle(bundle, app, app / 'Contents/Resources/totk')
        build_app.sign_app(app, self.root)
        self.assertIsNone(build_app.seal_problem(app))


if __name__ == '__main__':
    unittest.main()
