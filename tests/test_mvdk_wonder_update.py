"""The express update of Mario vs. Donkey Kong and Super Mario Bros. Wonder (update_runtime.py): the installed app made
again from its work folder, without the game files. The two one-command scripts (scripts/build_mvdk.py, build_wonder.py)
are the same but for names, versions and modules, so one class stands in for the tools of both; no game file is used."""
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


class SeadScript(ScriptCases):
    TREE = ''      # <work>/<TREE>: the copy of the game folder the script works in
    FOLDER = ''    # the version folder of the app the tests update
    CODE = ()      # its ExeFS files
    held = None    # the version of the update the game file holds too (a card image of both)

    def exefs(self, folder, name):
        return f'{name} of {folder}'.encode()

    def rewritten(self, folder, name):
        return f'{name} of {folder} for the Mac'.encode()

    def image(self, folder):
        return f'the RomFS of {folder}'.encode() * 40

    def stand_ins(self):
        script, pins = self.script, {}
        for folder, real in script.VERSIONS.items():
            pins[folder] = {**real, 'romfs': {'size': len(self.image(folder)), 'sha256': sha(self.image(folder))},
                            'exefs_sha256': {n: sha(self.exefs(folder, n)) for n in real['exefs_sha256']},
                            'rewritten_sha256': {f'{n}.patched.bin': sha(self.rewritten(folder, n)) for n in script.MODULES}}
        for name, value in (('VERSIONS', pins), ('EXPECTED', pins[script.VERSION]), ('VERSION', script.VERSION),
                            ('pinned_deps', lambda *names: None), ('git_fetch', lambda *args: None),
                            ('build_spirv_cross', lambda tree, logs: self.program(tree / 'build/spirv-cross/spirv-cross'))):
            self.patch(script, name, value)
        self.patch(self.build.adapter, 'resolve_outside_links', lambda *args, **options: [])

    @property
    def tree(self):
        return self.work / self.TREE

    def tool(self, name, words):
        tree, folder = self.tree, self.script.VERSION
        if name == 'sources':
            self.program(tree / 'prebuilt/macos-arm64/totk_xlate')
        elif name == 'venv':
            self.program(self.work / 'venv/bin/python')
        elif name == 'extract-exefs':
            out = self.after(words, '--output')
            for file in self.script.EXPECTED['exefs_sha256']:
                self.write(out / file, self.exefs(folder, file))
            self.write(out.parent / 'extraction-manifest.json', b'{"source": "%s"}' % words[2].encode())
        elif name == 'identify-game':
            return json.dumps({'ncas': [{'content_type': 1, 'bktr': False}, {'content_type': 0, 'bktr': False}]
                               + [{'content_type': 0, 'bktr': True}] * bool(self.held)}) + '\n'
        elif name == 'identify-update':
            self.assertIn('--update', words)
            for file in self.script.EXPECTED['exefs_sha256']:
                self.write(self.after(words, '--output') / file, self.exefs(self.held, file))
            self.write(self.after(words, '--output').parent / 'extraction-manifest.json', b'{"source": "%s"}' % words[2].encode())
        elif name == 'prepare-modules':
            self.write(self.after(words, '--output') / 'main-inventory.json', b'{}')
        elif name.startswith('rewrite-'):
            self.write(Path(words[3]) / f'{words[4]}.patched.bin', self.rewritten(folder, words[4]))
        elif name in ('merge-romfs', 'extract-romfs'):
            self.write(self.after(words, '--output') / 'romfs.bin', self.image(folder))
            self.write(self.after(words, '--output') / 'index.json', b'{"romfs_sha256": "%s"}' % sha(self.image(folder)).encode())
        elif name == 'runtime':
            self.assertIn(f'VERSION={folder}', words)
            self.made(tree, folder)
            self.write(tree / f'extracted/{folder}/romfs/runtime-index.bin', b'index')
        elif name == 'launcher':
            self.program(tree / 'build/app-launcher')
        elif name == 'app-icon':
            self.write(self.after(words, '--output'), b'icns')
        else:
            self.assertEqual(name, 'pip')

    def made(self, tree, folder):
        raise NotImplementedError

    def test_code_signed_again_by_a_dump_tool_is_updated_too(self):
        """Its main.npdm is not the pinned one: the build takes such a dump, and an update cannot make it again."""
        real = self.exefs
        self.exefs = lambda folder, name: b'signed again' if name == 'main.npdm' else real(folder, name)
        self.installed()
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertEqual(self.step_names(), list(self.STEPS))

    def test_the_icon_the_work_folder_has_is_kept(self):
        self.installed()
        icon = self.out / 'Contents/Resources/AppIcon.icns'
        self.assertEqual((self.make_again()[0], icon.read_bytes()), (0, b'icns'))
        (self.tree / 'build/AppIcon.icns').unlink()   # and an app that never had one is updated without
        self.assertEqual((self.make_again()[0], icon.exists()), (0, False))
        self.assertNotIn('app-icon', self.step_names())

    def test_the_game_data_is_neither_signed_nor_checked_again(self):
        self.installed()
        image = next((self.out / 'Contents/Helpers').glob('GameData-*.bundle')) / 'Contents/Resources/romfs.bin'
        before = image.stat().st_ino
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual(image.stat().st_ino, before)


class MarioVsDonkeyKong(SeadScript, unittest.TestCase):
    GAME, VERSION, SCRIPT, TREE = 'mvdk', 'v65536', 'games/mvdk/scripts/build_mvdk.py', 'mvdk'
    NEEDED = tuple(f'mvdk/extracted/{name}' for name in (
        'mvdk101/extraction-manifest.json', 'mvdk101/exefs/main', 'mvdk101/exefs/subsdk0', 'mvdk101/exefs/sdk',
        'mvdk101/romfs/index.json', 'mvdk101/romfs/romfs.bin', 'firmware/shared-fonts/manifest.json'))
    PINNED = tuple(f'mvdk/extracted/{name}' for name in (
        'mvdk101/exefs/main', 'mvdk101/romfs/index.json', 'firmware/shared-fonts/manifest.json'))
    IMAGE, REWRITTEN = 'mvdk/extracted/mvdk101/romfs/romfs.bin', 'mvdk/rewritten/mvdk101/main.patched.bin'

    def made(self, tree, folder):
        self.program(tree / 'build/mvdk-native')


class Wonder(SeadScript, unittest.TestCase):
    GAME, VERSION, SCRIPT, TREE = 'wonder', 'v327680', 'games/wonder/scripts/build_wonder.py', 'wonder'
    NEEDED = tuple(f'wonder/extracted/{name}' for name in (
        'wonder121/extraction-manifest.json', 'wonder121/exefs/main', 'wonder121/exefs/sdk',
        'wonder121/romfs/index.json', 'wonder121/romfs/romfs.bin', 'firmware/shared-fonts/manifest.json'))
    PINNED = tuple(f'wonder/extracted/{name}' for name in (
        'wonder121/exefs/main', 'wonder121/romfs/index.json', 'firmware/shared-fonts/manifest.json'))
    IMAGE, REWRITTEN = 'wonder/extracted/wonder121/romfs/romfs.bin', 'wonder/rewritten/wonder121/main.patched.bin'

    def made(self, tree, folder):
        self.program(tree / f'build/wonder-native{"" if folder == "wonder" else "-" + folder}')
        for name in ('runtime-tables.bin', 'rewriter.txt', 'romfs-config.txt', 'shared-fonts.txt'):
            self.write(tree / f'build/game-data/{folder}/{name}', name.encode())

    def test_each_app_is_updated_as_the_version_it_is(self):
        """A work folder that built both: 1.0.0 (the base game alone) and 1.2.1."""
        other = self.out.with_name('Wonder without the update.app')
        code, text = self.run_build('--shared-fonts', self.fonts, '--work', self.work, '-o', other)
        self.assertEqual(code, 0, text)
        self.installed()
        for app, shown, folder in ((other, '1.0.0', 'wonder'), (self.out, '1.2.1', 'wonder121')):
            self.calls.clear()
            code, text = self.run_update(app)
            self.assertEqual(code, 0, text)
            self.assertIn(f'VERSION={folder}', dict(self.calls)['runtime'])
            info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
            self.assertEqual(info['CFBundleShortVersionString'], shown)
            self.assertTrue((app / f'Contents/Helpers/GameData-{folder}.bundle').is_dir())

    def build_alone(self, *more):
        """The app built of one game file: (the version it says, the tools that ran, what was said)."""
        self.calls.clear()
        code, text = self.run_build('--shared-fonts', self.fonts, '--work', self.work, '-o', self.out, *more)
        self.assertEqual(code, 0, text)
        info = plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())
        return info['CFBundleShortVersionString'], dict(self.calls), text

    def test_the_update_on_a_card_is_the_version_built(self):
        """Issue #2629: a card image of the base game and its 1.2.1 update was built as 1.0.0 without a word."""
        self.held = 'wonder121'
        shown, calls, text = self.build_alone()
        self.assertEqual(shown, '1.2.1', text)
        self.assertIn('also holds the 1.2.1 update: building 1.2.1', text)
        self.assertEqual(calls['merge-romfs'][2:4], [str(self.game)] * 2)   # both titles are read from the one file
        self.assertNotIn('extract-romfs', calls)
        self.assertNotIn('extract-exefs', calls)   # the code it was told by is kept
        self.assertFalse((self.tree / 'extracted/update-detection').exists())
        self.assertNotIn('merge-romfs', self.build_alone()[1])   # the same card again: nothing is read twice
        self.assertEqual(self.run_update(self.out)[0], 0)        # and its express update needs no game file
        self.assertEqual(self.shown_version(), '1.2.1')

    def shown_version(self):
        return plistlib.loads((self.out / 'Contents/Info.plist').read_bytes())['CFBundleShortVersionString']

    def test_another_update_on_a_card_is_said_and_left_out(self):
        self.held = 'another version'
        shown, calls, text = self.build_alone()
        self.assertEqual(shown, '1.0.0', text)
        self.assertRegex(text, r'also holds an update, but not 1\.2\.1: building 1\.0\.0')
        self.assertFalse((self.tree / 'extracted/update-detection').exists())

    def test_the_base_game_alone_is_1_0_0_and_an_update_given_wins(self):
        shown, calls, text = self.build_alone()
        self.assertEqual(shown, '1.0.0', text)
        self.assertNotIn('also holds', text)
        self.held = 'another version'   # the card's own is not looked at when one is given
        shown, calls, text = self.build_alone('--update', self.update)
        self.assertEqual(shown, '1.2.1', text)
        self.assertNotIn('identify-game', calls)
        self.assertEqual(calls['merge-romfs'][2:4], [str(self.game), str(self.update)])


if __name__ == '__main__':
    unittest.main()
