"""Ocarina of Time's patched shaders: the App carries the sources its pipeline-archive tool compiled, and the game compiles
each once before the title (nvn_patched_ahead.h) instead of in the middle of a frame."""
import hashlib
import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'


def load_build():
    spec = importlib.util.spec_from_file_location('oot_build_patched', ROOT / 'games/oot/build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class PatchedShaders(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tree, self.build = Path(tmp.name), load_build()

    def put(self, text, mode='full', name=None):
        folder = self.tree / f'build/compute-pipelines/archive{self.build.shader_dirs(self.tree, mode)[2]}/variants'
        folder.mkdir(parents=True, exist_ok=True)
        (folder / f'{name or hashlib.sha256(text.encode()).hexdigest()}.metal').write_text(text)

    def test_no_sources_no_pack(self):
        self.assertIsNone(self.build.patched_shaders(self.tree))

    def test_each_kind_of_app_has_its_own(self):
        self.put('full')
        self.put('quick', 'title')
        full, quick = (self.build.patched_shaders(self.tree, m) for m in ('full', 'title'))
        self.assertNotEqual(full, quick)
        self.assertNotEqual(full.read_bytes(), quick.read_bytes())

    @unittest.skipUnless(sys.platform == 'darwin', 'needs clang and Foundation')
    def test_the_game_compiles_every_source_once(self):
        for text in ('one', 'two é', 'bad three'):
            self.put(text)
        self.put('left out', name='0' * 64)
        pack, probe = self.build.patched_shaders(self.tree), self.tree / 'probe'
        subprocess.run(['clang', '-fobjc-arc', '-Wall', '-Werror', '-I', NVN, ROOT / 'tests/patched_ahead_probe.m', '-framework',
                        'Foundation', '-o', probe], check=True)
        read = lambda p: subprocess.run([probe, p], check=True, capture_output=True, text=True).stdout.splitlines()
        self.assertEqual(read(pack), ['bad three', 'one', 'two é', 'failed 1'])
        broken = self.tree / 'broken'
        broken.write_bytes(pack.read_bytes()[:-4])
        self.assertEqual(read(broken), ['unreadable'])
        self.assertEqual(read(self.tree / 'missing'), ['unreadable'])


if __name__ == '__main__':
    unittest.main()
