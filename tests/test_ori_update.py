"""The express update of Ori and the Blind Forest (update_runtime.py): scripts/build_ori.py's own steps in its copy in the
work folder of an earlier build, without the game files. No game file is used: the script's tools are stand-ins."""
import hashlib
import json
from pathlib import Path
import shutil
import sys
import types
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from port_update_cases import ScriptCases  # noqa: E402


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Ori(ScriptCases, unittest.TestCase):
    GAME, VERSION, SCRIPT = 'ori', 'v101', 'games/ori/scripts/build_ori.py'
    STEPS, BEFORE = ('sources', 'runtime'), 1
    NEEDED = tuple(f'ori/extracted/{name}' for name in (
        'v101/extraction-manifest.json', 'v101/exefs/main', 'v101/exefs/subsdk0', 'v101/romfs/index.json',
        'v101/romfs/romfs.bin', 'firmware/shared-fonts/manifest.json'))
    PINNED = tuple(f'ori/extracted/{name}' for name in (
        'v101/exefs/main', 'v101/romfs/index.json', 'v101/romfs/romfs.bin', 'firmware/shared-fonts/manifest.json'))
    IMAGE = 'ori/extracted/v101/romfs/romfs.bin'

    def stand_ins(self):
        script, build, tree = self.script, self.build, self.work / 'ori'
        self.image, self.packages = b'the RomFS of Ori' * 40, b'lz4==4.4.5\n'
        pins = {**script.EXPECTED, 'exefs': {n: sha(n.encode()) for n in script.EXPECTED['exefs']}}
        for name, value in (('ORI', tree), ('EXPECTED', pins), ('DATA', self.tmp / 'home/Ori'),
                            ('card_update', lambda game, update, keys: update),
                            # the script starts itself again in its own Python: here it is in it already
                            ('sys', types.SimpleNamespace(**{**vars(sys), 'prefix': str(tree / '.venv')}))):
            self.patch(script, name, value)
        self.patch(build, 'copy_tree', self.copied)
        self.patch(build, 'deps_env', dict)
        self.patch(build.bundle, 'register', lambda app: self.registered.append(str(app)))
        self.patch(build.bundle, 'remove_in_background', shutil.rmtree)

    def ran_from(self):
        return self.work / 'ori/scripts/build_ori.py'

    def partial(self):
        return self.build.staging(self.out)

    def copied(self, work):
        self.calls.append(('sources', []))
        tree = work / 'ori'
        self.write(tree / 'third_party/d2r/patch_nso.py', b'the rewriter')
        self.write(tree / 'third_party/d2r_gfx/gfx/nvn/dmsh_chain.h', b'#define DMSH_CHAIN "one"\n')
        self.write(tree / 'requirements.txt', self.packages)
        return tree

    def tool(self, name, words):
        tree = self.work / 'ori'
        if name == 'extract_exefs':
            for file in ('rtld', *self.script.EXPECTED['exefs']):
                self.write(self.after(words, '--output') / file, file.encode())
            self.write(self.after(words, '--output').parent / 'extraction-manifest.json', b'{}')
        elif name.startswith('rewrite-'):
            out = tree / words[3]
            self.write(out / f'{words[4]}.patched.bin', b'for the Mac')
            self.write(out / 'build_src.sha256', f'{sha(b"the rewriter")}  patch_nso.py\n'.encode())
        elif name == 'extract_romfs':
            out = self.after(words, '--output')
            self.write(out / 'romfs.bin', self.image)
            self.write(out / 'index.json', json.dumps({'status': 'pass', 'romfs_size': len(self.image),
                                                       'romfs_sha256': sha(self.image)}).encode())
        elif name == 'icon':
            self.write(self.after(words, '--output'), b'icns')
        elif name == 'runtime':
            for program in ('ori-native', 'shader-service/totk_xlate', 'spirv-cross/spirv-cross'):
                self.program(tree / 'build' / program)
            self.write(tree / 'extracted/v101/romfs/runtime-index.bin', b'index')
        else:
            self.assertEqual(name, 'hactool')

    def new_rewriter(self):
        """Nothing pins the rewrite: it names the rewriter that made it."""
        (self.work / 'ori/rewritten/v101/build_src.sha256').write_text(f'{"0" * 64}  patch_nso.py\n')

    def test_new_packages_are_installed(self):
        """The new code may need others than the work folder's Python was made with."""
        self.installed()
        self.started.clear()
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual([words for words in self.started if 'pip' in words], [])
        self.packages = b'lz4==4.4.5\nzstandard==0.25.0\n'
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual(len([words for words in self.started if 'pip' in words]), 1)


if __name__ == '__main__':
    unittest.main()
