"""The express update of Octopath Traveler 0 (update_runtime.py): scripts/build_ot0.py's own steps on the work folder of
an earlier build, without the game files. No game file is used: the script's tools are stand-ins."""
import hashlib
import json
from pathlib import Path
import plistlib
import shutil
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from port_update_cases import ScriptCases  # noqa: E402


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Octopath(ScriptCases, unittest.TestCase):
    GAME, VERSION, SCRIPT = 'ot0', 'v327680', 'games/ot0/scripts/build_ot0.py'
    STEPS, BEFORE = ('prepare', 'runtime', 'app'), 0
    NEEDED = ('extracted/v105/extraction-manifest.json', 'extracted/v105/exefs/main', 'extracted/v105/exefs/subsdk0',
              'extracted/v105/romfs/index.json', 'extracted/v105/romfs/romfs.bin')
    PINNED = ('extracted/v105/exefs/main', 'extracted/v105/romfs/index.json', 'extracted/v105/romfs/romfs.bin')
    IMAGE, REWRITTEN = 'extracted/v105/romfs/romfs.bin', 'rewritten/v105/main.patched.bin'

    def load(self, path, name):
        sys.modules.pop('versions', None)   # another game's scripts/versions.py
        self.addCleanup(sys.modules.pop, 'versions', None)
        return super().load(path, name)

    def stand_ins(self):
        script, pins = self.script, {}
        self.given = 'v105'   # the update the player gives
        for folder, real in script.versions.VERSIONS.items():
            image = self.image(folder)
            pins[folder] = {**real, 'romfs': {**real['romfs'], 'size': len(image), 'sha256': sha(image)},
                            'exefs_sha256': {n: sha(f'{n} of {folder}'.encode()) for n in real['exefs_sha256']},
                            'rewritten_sha256': {f'{n}.patched.bin': sha(f'{n}.patched.bin of {folder}'.encode())
                                                 for n in script.MODULES}}
        self.patch(script.versions, 'VERSIONS', pins)
        self.patch(script, 'pinned_deps', lambda *names: None)
        self.patch(script, 'filesystem', lambda path: 'apfs')
        self.patch(self.build.bundle, 'register', lambda app: self.registered.append(str(app)))
        self.patch(self.build.bundle, 'remove_in_background', shutil.rmtree)

    def image(self, folder):
        return f'the RomFS of {folder}'.encode() * 40

    def partial(self):
        return self.build.staging(self.out)

    def tool(self, name, words):
        given = dict(word.split('=', 1) for word in words if '=' in word)
        if name == 'venv':
            self.program(self.work / 'venv/bin/python')
        elif name == 'extract_code':
            folder = self.after(words, '--work') / f'extracted/{self.given}'
            for file in self.script.versions.expected(self.given)['exefs_sha256']:
                self.write(folder / 'exefs' / file, f'{file} of {self.given}'.encode())
            self.write(folder / 'extraction-manifest.json', b'{}')
        elif name == 'merge_romfs':
            folder, image = self.work / f'extracted/{self.given}/romfs', self.image(self.given)
            self.write(folder / 'romfs.bin', image)
            self.write(folder / 'index.json', json.dumps({'status': 'pass', 'romfs_sha256': sha(image), 'romfs_size': len(image)}).encode())
        elif name.startswith('rewrite-'):
            for suffix in self.script.REWRITE_FILES:
                file = f'{words[4]}.{suffix}'
                self.write(Path(words[3]) / file, f'{file} of {Path(words[3]).name}'.encode())
        elif name == 'app':
            self.packed(Path(given['APP']), given)
        else:
            self.assertIn(name, ('pip', 'prepare', 'runtime'))

    def packed(self, app, given):
        """make app: the program, the image where the game data bundle's link goes, and what made the app."""
        self.program(app / 'Contents/MacOS/OT0')
        self.write(app / f'Contents/Resources/game/extracted/{given["VERSION"]}/romfs/romfs.bin', b'a clone')
        shown = self.script.versions.expected(given['VERSION'])['display_version']
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({
            'CFBundleIdentifier': self.build.BUNDLE_ID, 'CFBundleExecutable': 'OT0', 'CFBundlePackageType': 'APPL',
            'CFBundleShortVersionString': shown, 'MNGWorkFolder': given['MNG_WORK'], 'MNGSourceRepo': given['MNG_REPO']}))

    def test_an_app_of_an_older_version_is_updated_as_that_one(self):
        """The work folder of a player who built 1.0.3, and 1.0.5 after it for another app."""
        other = self.out.with_name('Octopath 1.0.3.app')
        self.given = 'v103'
        code, text = self.run_build('--update', self.update, '--work', self.work, '-o', other)
        self.assertEqual(code, 0, text)
        self.given = 'v105'
        self.installed()
        code, text = self.run_update(other)
        self.assertEqual(code, 0, text)
        self.assertIn('VERSION=v103', dict(self.calls)['app'])
        info = plistlib.loads((other / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleShortVersionString'], '1.0.3')

    def test_the_game_data_is_carried_as_it_was(self):
        self.installed()
        image = next((self.out / 'Contents/Helpers').glob('GameData-*.bundle')) / 'Contents/Resources/romfs.bin'
        before = image.stat().st_ino
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual(image.stat().st_ino, before)


if __name__ == '__main__':
    unittest.main()
