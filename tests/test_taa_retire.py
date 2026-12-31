"""Edge smoothing gives back what it replaces, and takes one scene a frame (reports 1661-1663: 24 GB after videos).
The game's textures it remembers are held to the frame's end (report 2165)."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GFX = 'third_party/d2r_gfx/gfx/nvn'
HEADER = ROOT / 'shared' / GFX / 'gfx_retired.h'
# name: (folder the file is found through, file, defines); every section of every copy
COPIES = {
    'totk': ('games/totk', 'totk_taa.m', ()),
    'botw190': ('games/totk', 'totk_taa.m', ('GAME_BOTW=1', 'GAME_BOTW190=1')),
    'oot': ('games/oot', 'totk_taa.m', ('GAME_OOT=1',)),
    'splr': ('games/totk', 'totk_taa.m', ('GAME_SPLR=1',)),
    'fefw': ('games/fefw', 'fefw_taa.m', ()),
    'mvdk': ('games/mvdk', 'totk_taa.m', ('GAME_MVDK=1',)),
    'wonder': ('games/wonder', 'totk_taa.m', ('GAME_WONDER=1',)),
    'mk8dx': ('games/mk8dx', 'totk_taa.m', ('GAME_MK8DX=1',)),
}


class OneList(unittest.TestCase):
    def test_every_copy_uses_the_shared_list(self):
        for name in ('totk_taa.m', 'fefw_taa.m'):
            for path in [*ROOT.glob(f'games/*/{GFX}/{name}'), *ROOT.glob(f'shared/{GFX}/{name}')]:
                with self.subTest(path=str(path.relative_to(ROOT))):
                    text = path.read_text()
                    self.assertTrue('#include "gfx_retired.h"' in text, 'has a list of its own')
                    self.assertFalse('int nold' in text, 'has a table that fills up')
                    self.assertFalse('__unsafe_unretained' in text, "remembers a texture of the game's without holding it")
                    self.assertTrue((path.parent / 'gfx_retired.h').exists(), 'the header is not beside the file')
                    self.assertEqual((path.parent / 'gfx_retired.h').resolve(), HEADER.resolve())


@unittest.skipUnless(sys.platform == 'darwin', 'Metal')
class Replaced(unittest.TestCase):
    def check(self, name):
        game, file, defines = COPIES[name]
        folder = ROOT / game / GFX
        with tempfile.TemporaryDirectory() as out:
            binary = Path(out) / name
            build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Werror', '-Wno-unused-function', '-Wno-deprecated-declarations',
                                    f'-DTAA_FILE="{file}"', *(f'-D{d}' for d in defines),
                                    *(['-DTAA_COMPOSED_TWICE'] if game == 'games/totk' else []),
                                    f'-I{folder}', str(ROOT / 'tests/taa_retire_probe.m'),
                                    '-framework', 'Foundation', '-framework', 'Metal', '-framework', 'MetalFX', '-o', str(binary)],
                                   capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stderr[-3000:])
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=60)
            if run.returncode == 77:
                self.skipTest('no Metal 4 device')
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr[-2000:])


for _name in COPIES:
    setattr(Replaced, f'test_{_name}', lambda self, name=_name: self.check(name))

if __name__ == '__main__':
    unittest.main()
