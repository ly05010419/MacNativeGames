"""games/jamboree/build.py, the steps before games/jamboree/scripts/build_jamboree.py (tests/test_launcher_jamboree.py
checks its place in MNG Launcher). No game file is used: the readers of game files are stand-ins, and the merged image is
made up. What build_jamboree.py itself does is tested in games/jamboree/tests."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# Stands in for build_jamboree.py: its step lines, then an app at --output, or its ERROR line when FAKE_FAIL is set
FAKE_SCRIPT = '''
import os, plistlib, sys
from pathlib import Path
args = sys.argv[1:]
value = lambda name: args[args.index(name) + 1]
assert not Path(value('--work')).exists(), 'its work folder starts from nothing'
assert (Path(value('--input')) / 'merged-romfs/romfs.bin').is_file()
print('1. data: verify game', flush=True)
print('5. app: assemble', flush=True)
if os.environ.get('FAKE_FAIL'):
    sys.exit('ERROR: RomFS digest mismatch')
app = Path(value('--output')) / 'Contents'
app.mkdir(parents=True, exist_ok=True)
(app / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.jamboree'}))
'''


class Build(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.build = load('jamboree_build_test', 'games/jamboree/build.py')
        self.game, self.update, self.keys = self.tmp / 'base.nsp', self.tmp / 'update.nsp', self.tmp / 'my keys'
        for path in (self.game, self.update, self.keys):
            path.write_bytes(b'PFS0')
        self.work, self.app = self.tmp / 'work', self.tmp / 'Super Mario Party Jamboree.app'
        self.fonts = self.tmp / 'fonts'
        script = self.tmp / 'fake_build_jamboree.py'
        script.write_text(FAKE_SCRIPT)
        self.ran = []
        for name, value in (('SCRIPT', script), ('deps_env', dict), ('spirv_cross', lambda work: self.tmp / 'cross'),
                            ('check_space', lambda work: None)):
            self.patch(self.build, name, value)
        self.patch(self.build.adapter, 'python_for', lambda work, **k: Path(sys.executable))
        self.patch(self.build.adapter, 'run_logged', self.reader)
        self.patch(self.build.adapter, 'fonts_ready', lambda folder, keys=(): True)

    def patch(self, thing, name, value):
        patcher = mock.patch.object(thing, name, value)
        patcher.start()
        self.addCleanup(patcher.stop)

    def reader(self, cmd, work, name, **_):
        """A reader of the game files: writes what the real one leaves."""
        cmd = [str(c) for c in cmd]
        self.ran.append((name, cmd))
        if name == 'app-icon':
            raise ValueError('app-icon failed (full output: x)')   # a build goes on without an icon
        out = Path(cmd[cmd.index('--output') + 1])
        out.mkdir()
        if name == 'merge-romfs':
            (out / 'romfs.bin').write_bytes(b'image')

    def run_build(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            code = self.build.main([str(self.game), '-k', str(self.keys), '--shared-fonts', str(self.fonts),
                                    '--work', str(self.work), '-o', str(self.app), *extra])
        return code, out.getvalue()

    def with_update(self):
        return self.run_build('--update', str(self.update))

    def test_the_steps_are_the_launcher_s_and_the_app_is_made(self):
        code, text = self.with_update()
        self.assertEqual(code, 0, text)
        self.assertEqual(re.findall(r'^\[[0-9:]{8}\] (\d/\d \w+): ', text, re.M),
                         ['1/7 tools', '2/7 data', '3/7 data', '7/7 app'])
        self.assertTrue((self.app / 'Contents/Info.plist').is_file())
        readers = dict(self.ran)
        self.assertEqual(set(readers), {'extract-exefs', 'merge-romfs', 'app-icon'})
        self.assertIn(str(self.update), readers['extract-exefs'])        # the code is the update's
        self.assertIn('--update', readers['extract-exefs'])
        merge = readers['merge-romfs']
        self.assertLess(merge.index(str(self.game)), merge.index(str(self.update)))
        self.assertFalse((self.work / 'input').exists(), 'the second copy of the game data goes when the app is made')

    def test_a_stopped_build_keeps_the_extraction_for_the_next_try(self):
        with mock.patch.dict(os.environ, FAKE_FAIL='1'):
            code, text = self.with_update()
        self.assertEqual(code, 1)
        self.assertIn('RomFS digest mismatch', text)
        self.ran.clear()
        self.assertEqual(self.with_update()[0], 0)
        self.assertEqual(self.ran, [])                                   # nothing read again
        with mock.patch.dict(os.environ, FAKE_FAIL='1'):
            self.with_update()
        self.update.write_bytes(b'PFS0 another file')
        self.ran.clear()
        self.with_update()
        self.assertIn('merge-romfs', dict(self.ran))                     # another update: read

    def test_refusals_say_why(self):
        self.assertIn('give its 2.3.0 update', self.run_build()[1])
        self.assertIn('takes no add-on packages', self.run_build('--dlc', str(self.update))[1])
        (self.app / 'Contents').mkdir(parents=True)
        (self.app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'com.example.other'}))
        code, text = self.with_update()
        self.assertEqual(code, 1)
        self.assertIn('is not a Super Mario Party Jamboree app', text)
        self.assertEqual(plistlib.loads((self.app / 'Contents/Info.plist').read_bytes())['CFBundleIdentifier'],
                         'com.example.other')

    def test_an_app_of_the_game_is_replaced(self):
        self.assertEqual(self.with_update()[0], 0)
        self.assertEqual(self.with_update()[0], 0)

    def test_without_fonts_the_open_ones_go_in(self):
        from tools.deps import open_fonts
        with mock.patch.object(open_fonts, 'open_fonts', return_value=self.fonts):
            self.assertEqual(self.build.fonts('py', self.game, self.keys, self.work), self.fonts)
            card = self.tmp / 'card.xci'
            self.reader = None
            with mock.patch.object(self.build.adapter, 'run_logged', side_effect=ValueError('none')):
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(self.build.fonts('py', card, self.keys, self.work), self.fonts)
                with self.assertRaises(ValueError):   # the player's own firmware that cannot be read is said
                    self.build.fonts('py', self.game, self.keys, self.work, firmware=self.tmp)


class Pins(unittest.TestCase):
    def test_one_name_id_and_spirv_cross_commit(self):
        build = load('jamboree_build_pins', 'games/jamboree/build.py')
        package = (ROOT / 'games/jamboree/scripts/package_app.py').read_text()
        self.assertIn(f"NAME = '{build.APP_NAME}'", package)
        self.assertIn(f"BUNDLE_ID = '{build.BUNDLE_ID}'", package)
        make = (ROOT / 'games/jamboree/Makefile').read_text()
        self.assertEqual(re.search(r'^SPIRV_CROSS_COMMIT := (\w+)$', make, re.M)[1], build.SPIRV_CROSS[1])

    def test_the_readers_take_the_arguments_given(self):
        for script, words in (('extract_exefs.py', ("'--update'", "'--title-id'", "'--output'")),
                              ('merge_romfs.py', ("'base'", "'update'", "'--title'", "'--output'")),
                              ('extract_app_icon.py', ("'--title'", "'--output'")),
                              ('extract_shared_fonts.py', ("'--xci'", "'--firmware'", "'--output'"))):
            text = (ROOT / 'games/wonder/scripts' / script).read_text()
            for word in words:
                self.assertIn(f'add_argument({word}', text, script)


class MergedImage(unittest.TestCase):
    """inputs.pack takes the merged image's files without writing them out: the same image as from loose files."""

    def test_the_image_packs_as_its_loose_files_do(self):
        inputs = load('jamboree_inputs_test', 'games/jamboree/scripts/inputs.py')
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        content = {'b/z.bin': b'zz' * 700, 'a.bin': b'a' * 5, 'b/empty': b'', 'Ü.bin': b'last'}
        image, rows = b'HEADER', []
        for name, data in content.items():
            (tmp / 'loose' / name).parent.mkdir(parents=True, exist_ok=True)
            (tmp / 'loose' / name).write_bytes(data)
            rows.append(dict(path=name, offset=len(image), size=len(data)))
            image += data + b'\0\0\0'
        (tmp / 'merged').mkdir()
        (tmp / 'merged/romfs.bin').write_bytes(image)
        (tmp / 'merged/index.json').write_text(json.dumps(dict(files=rows)))
        whole = b''.join(content[n] for n in sorted(content, key=str.encode))
        pins = dict(romfs_files=4, romfs_size=len(whole), romfs_sha256=hashlib.sha256(whole).hexdigest())
        with mock.patch.dict(inputs.EXPECTED, pins), mock.patch.object(inputs, 'CHUNK', 64):
            packed = inputs.pack(inputs.merged(tmp / 'merged'), tmp / 'one')
            self.assertEqual(packed, inputs.pack(inputs.loose(tmp / 'loose'), tmp / 'two'))
            self.assertEqual((tmp / 'one/romfs.bin').read_bytes(), whole)
            (tmp / 'merged/romfs.bin').write_bytes(image[:-20])
            with self.assertRaisesRegex(ValueError, 'ends early|digest mismatch'):
                inputs.pack(inputs.merged(tmp / 'merged'), tmp / 'short')


if __name__ == '__main__':
    unittest.main()
