"""The express update of Persona 5 Royal (update_runtime.py): scripts/build_p5r.py's own steps and scripts/package_app.py on
the work folder of an earlier build, without the game files. No game file is used: the scripts' tools are stand-ins."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import shutil
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from port_update_cases import ScriptCases  # noqa: E402


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Persona(ScriptCases, unittest.TestCase):
    GAME, VERSION, SCRIPT, ERROR = 'p5r', 'v65536', 'games/p5r/scripts/build_p5r.py', 'Stop'
    STEPS, BEFORE, REWRITE = ('the loader tables', 'make runtime', 'app'), 0, 'rewriting main'
    NEEDED = tuple(f'extracted/local/{name}' for name in ('exefs/main', 'exefs/main.npdm', 'romfs/index.json',
                                                          'romfs/romfs.bin'))
    PINNED = tuple(f'extracted/local/{name}' for name in ('exefs/main', 'romfs/index.json', 'romfs/romfs.bin'))
    IMAGE, REWRITTEN = 'extracted/local/romfs/romfs.bin', 'rewritten/local/main.patched.bin'
    FAILING, FAILED = 'make runtime', r'(?m)^ERROR: build_p5r\.py stopped: make runtime failed'

    def stand_ins(self):
        self.image = b'the RomFS of Persona 5 Royal' * 40
        self.package = self.load('games/p5r/scripts/package_app.py', 'p5r_update_package')
        real = self.script.EXPECTED
        pins = {**real, 'exefs_sha256': {n: sha(n.encode()) for n in real['exefs_sha256']},
                'rewritten_sha256': {n: sha(n.encode()) for n in real['rewritten_sha256']}}
        bundle = self.package.bundle
        for thing, name, value in (
                (self.script, 'EXPECTED', pins), (self.package, 'EXPECTED', pins),
                (self.script, 'spirv_cross', lambda work: None), (self.package, 'SMALLEST_IMAGE', 100),
                (self.build, 'python_env', lambda work: Path(sys.executable)), (self.build, 'deps_env', dict),
                (self.build, 'toolchain', lambda: None), (self.build, 'free_gb', lambda path: 100.0),
                (self.build, 'tickets', lambda path: []),
                (bundle, 'compile_launcher', lambda source, output, **_: self.program(output)),
                (bundle, 'check_launcher', lambda executable: None),
                (bundle, 'register', lambda app: self.registered.append(str(app))),
                (bundle, 'remove_in_background', shutil.rmtree)):
            self.patch(thing, name, value)

    def relay(self, cmd, **_):
        """Both scripts, each with its error as MNG Launcher gets it."""
        cmd, said = [str(c) for c in cmd], io.StringIO()
        with contextlib.redirect_stderr(said), mock.patch.object(sys, 'argv', cmd[1:]):
            if cmd[1] == str(self.build.PACKAGE_SCRIPT):
                self.calls.append(('app', cmd[2:]))
                code = self.package.main()
            else:
                self.assertEqual(cmd[1], str(self.build.BUILD_SCRIPT))
                code = self.script.main(cmd[2:])
        if code:
            raise ValueError(f'{Path(cmd[1]).name} stopped: {said.getvalue().strip().removeprefix("ERROR: ")}')

    def tool(self, name, words):
        if name == 'extracting the ExeFS':
            for file in ('rtld', *self.script.EXPECTED['exefs_sha256']):
                self.write(self.after(words, '--output') / file, file.encode())
        elif name == 'merging the RomFS':
            out = self.after(words, '--output')
            self.write(out / 'romfs.bin', self.image)
            self.write(out / 'index.json', json.dumps({
                'status': 'pass', 'romfs_size': len(self.image), 'romfs_sha256': sha(self.image),
                'base': {'source_size': self.game.stat().st_size},
                'update': {'source_size': self.update.stat().st_size}}).encode())
        elif name.startswith('rewriting '):
            self.write(Path(words[4]) / f'{words[5]}.patched.bin', f'{words[5]}.patched.bin'.encode())
        elif name == 'the loader tables':
            self.write(self.work / 'extracted/local/romfs/runtime-index.bin', b'index')
        elif name == 'make runtime':
            for program in ('p5r-native', 'shader-service/totk_xlate', 'spirv-cross/spirv-cross'):
                self.program(self.work / 'build' / program)
        else:
            self.assertEqual(name, 'extracting the icon')
            self.write(self.after(words, '--output'), b'icns')

    def test_the_icon_of_the_full_build_stays(self):
        self.installed()
        (self.out / 'Contents/Resources/AppIcon.icns').unlink()
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual((self.out / 'Contents/Resources/AppIcon.icns').read_bytes(), b'icns')
        (self.work / 'build/AppIcon.icns').unlink()   # a work folder without one: the app goes without, too
        code, text = self.make_again()
        self.assertEqual(code, 0, text)
        self.assertFalse((self.out / 'Contents/Resources/AppIcon.icns').exists())

    def test_the_game_data_is_carried_as_it_was(self):
        self.installed()
        image = self.out / 'Contents/Helpers/GameData-1.0.2.bundle/Contents/Resources/romfs.bin'
        before = image.stat().st_ino
        self.assertEqual(self.make_again()[0], 0)
        self.assertEqual(image.stat().st_ino, before)

    def test_an_app_on_another_disk_needs_room_for_a_copy(self):
        """The image is a clone only on the work folder's volume."""
        self.installed()
        self.patch(self.build, 'free_gb', lambda path: 1.0)
        code, text = self.make_again()
        self.assertEqual(code, 1)
        self.assertIn('needs about 2 GB free for the work folder', text)
        self.as_it_was()


if __name__ == '__main__':
    unittest.main()
