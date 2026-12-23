"""The express update of Super Smash Bros. Ultimate (update_runtime.py): scripts/build_ssbu.py's own steps on the work
folder of an earlier build, without the game files. No game file is used: the script's tools are stand-ins."""
import hashlib
import json
from pathlib import Path
import plistlib
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from port_update_cases import ScriptCases  # noqa: E402


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Smash(ScriptCases, unittest.TestCase):
    GAME, VERSION, SCRIPT = 'ssbu', 'v1305', 'games/ssbu/scripts/build_ssbu.py'
    STEPS = ('pip', 'prepare-runtime', 'shader-tools', 'shader-seed', 'shader-list-export', 'shader-libs', 'runtime',
             'launcher', 'sign-app')
    BEFORE = 1
    NEEDED = ('extracted/v1305/exefs/main', 'extracted/v1305/exefs/subsdk0', 'extracted/v1305/romfs/index.json',
              'extracted/v1305/romfs/romfs.bin', 'extracted/firmware/shared-fonts/manifest.json')
    PINNED = ('extracted/v1305/exefs/main', 'extracted/v1305/romfs/index.json',
              'extracted/firmware/shared-fonts/manifest.json')
    IMAGE, REWRITTEN = 'extracted/v1305/romfs/romfs.bin', 'rewritten/v1305/main.patched.bin'

    def stand_ins(self):
        script, pins = self.script, {}
        self.given = 'v1305'   # the update the player gives
        for folder, real in script.VERSIONS.items():
            image = self.image(folder)
            pins[folder] = {**real, 'romfs': {**real['romfs'], 'size': len(image), 'sha256': sha(image)},
                            'exefs_sha256': {n: sha(f'{n} of {folder}'.encode()) for n in real['exefs_sha256']},
                            'rewritten_sha256': {f'{n}.patched.bin': sha(f'{n} of {folder} for the Mac'.encode())
                                                 for n in script.MODULES}}
        for name, value in (('VERSIONS', pins), ('EXPECTED', pins['v1302']), ('VERSION', 'v1302'),
                            ('pinned_deps', lambda *names: None), ('running_from', lambda work: [])):
            self.patch(script, name, value)

    def image(self, folder):
        return f'the RomFS of {folder}'.encode() * 40

    def tool(self, name, words):
        work, build, folder = self.work, self.work / 'build', self.script.VERSION
        if name == 'venv':
            self.program(work / 'venv/bin/python')
        elif name == 'extract-code':
            out = self.after(words, '--output')
            for file in self.script.EXPECTED['exefs_sha256']:
                self.write(out / file, f'{file} of {self.given}'.encode())
            self.write(out.parent / 'extraction-manifest.json', b'{}')
        elif name == 'merge-romfs':
            out, image = self.after(words, '--output'), self.image(folder)
            self.write(out / 'romfs.bin', image)
            self.write(out / 'index.json', json.dumps({'status': 'pass', 'romfs_sha256': sha(image)}).encode())
        elif name == 'extract-nros':
            out = self.after(words, '--output')
            self.write(out / f'{sha(b"a fighter")}.nro', b'a fighter')
            self.write(out / 'manifest.json', json.dumps({'status': 'pass', 'found': 1, 'listed': 1,
                                                          'modules': [{'sha256': sha(b'a fighter')}]}).encode())
        elif name == 'rewrite-nros':
            for kind in self.script.NRO_FILES:
                self.write(self.after(words, '--output') / f'{sha(b"a fighter")}.{kind}', kind.encode())
        elif name.startswith('rewrite-'):
            self.write(Path(words[3]) / f'{words[4]}.patched.bin', f'{words[4]} of {folder} for the Mac'.encode())
        elif name == 'prepare-runtime':
            self.write(work / f'extracted/{folder}/romfs/runtime-index.bin', b'index')
            if '--shared-fonts' in words:
                for font in self.after(words, '--shared-fonts').iterdir():
                    self.write(work / 'extracted/firmware/shared-fonts' / font.name, font.read_bytes())
        elif name == 'shader-tools':
            self.program(build / 'shader-service/totk_xlate')
            self.program(build / 'spirv-cross/spirv-cross')
        elif name == 'shader-seed':
            self.write(build / 'shader-seed/seed-manifest.json', b'{}')
        elif name == 'shader-list-export':
            self.write(Path(words[-2]), b'manifest')
            self.write(Path(words[-1]), b'title')
        elif name == 'shader-libs':
            self.write(build / 'shader-libs/one.metallib', b'lib')
        elif name == 'runtime':
            self.assertIn(f'VERSION={folder}', words)
            self.program(build / 'ssbu-native')
        elif name == 'launcher':
            self.program(build / 'app-launcher')
        elif name == 'app-icon':
            self.write(self.after(words, '--output'), b'icns')
        elif name == 'extract-dlc':
            self.write(self.after(words, '--output') / 'owned.txt', b'1\n')
            self.write(self.after(words, '--output') / 'manifest.json', b'{"status": "pass", "count": 1}')
        else:
            self.assertEqual(name, 'pip')

    def test_the_fighters_the_player_owns_stay(self):
        """The list of owned add-ons is read from their files, which an update does not have either."""
        dlc = self.tmp / 'Fighter.nsp'
        dlc.write_bytes(b'PFS0')
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--dlc', dlc,
                                    '--work', self.work, '-o', self.out)
        self.assertEqual(code, 0, text)
        dlc.unlink()
        self.installed()   # a build without add-ons keeps the list too
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual((self.out / 'Contents/Resources/totk/build/dlc/owned.txt').read_text(), '1\n')

    def test_an_app_of_13_0_2_is_updated_as_13_0_2(self):
        """The work folder of a player who built 13.0.2, and 13.0.5 after it for another app."""
        other = self.out.with_name('Smash 13.0.2.app')
        self.given = 'v1302'
        code, text = self.run_build('--update', self.update, '--shared-fonts', self.fonts, '--work', self.work, '-o', other)
        self.assertEqual(code, 0, text)
        self.given = 'v1305'
        self.installed()
        code, text = self.run_update(other)
        self.assertEqual(code, 0, text)
        self.assertIn('VERSION=v1302', dict(self.calls)['runtime'])
        info = plistlib.loads((other / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleShortVersionString'], '13.0.2')
        self.assertTrue((other / 'Contents/Helpers/GameData-v1302.bundle').is_dir())


if __name__ == '__main__':
    unittest.main()
