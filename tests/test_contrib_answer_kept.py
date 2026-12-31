"""The answer to "contribute shaders?" goes along when an app's contribution file changes folders (2026-12-31: Tears of the
Kingdom, updated by MNG Launcher, asked a player again who had answered; the answer lay beside the file's old place).
Each launcher's own contrib_file is built and run inside an app whose Info.plist names the new folder."""
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
import unittest

import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from game_build import game_define  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
HEADERS = {'fefw': 'fefw_contrib_upload.h'}
# what each launcher's file is called there, and the macros it is named with
FILES = {'totk': ('shader-list-contribution.txt', ['-DGAME_FOLDER="TOTK"', '-DTOTK_GAME_DIR="totk"']),
         'cp77': ('shader-list-contribution-cp77.txt', ['-DGAME_FOLDER="CP77"', '-DTOTK_GAME_DIR="cp77"']),
         'fefw': ('shader-list-contribution-fefw.txt', ['-DGAME_FOLDER="FEFW"', '-DTOTK_GAME_DIR="fefw"']),
         'oot': ('shader-list-contribution-oot.txt', ['-DGAME_FOLDER="OOT"', '-DTOTK_GAME_DIR="oot"']),
         'mvdk': (None, []), 'wonder': (None, [])}
DEFINES = {'oot': ['-DGAME_OOT=1', '-DGAME_NS2=1'], 'cp77': ['-DGAME_CP77=1', '-DGAME_NS2=1']}


def contrib_file(game):
    text = (ROOT / f'games/{game}/app/launcher.m').read_text()
    start = text.index('static NSString *contrib_file')
    return text[start:text.index('\n}\n', start) + 3]


@unittest.skipUnless(shutil.which('xcrun'), 'needs the Xcode command line tools')
class AnswerKept(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)

    def app(self, game):
        """(the app's program, its data folder, the folder its Info.plist names)"""
        root = Path(self.tmp.name) / f'{game}-{self.id().rsplit(".", 1)[-1]}'
        data, folder, macos = root / 'data', root / 'Launcher/shader-list-contribution', root / 'Game.app/Contents/MacOS'
        for path in (data, folder, macos):
            path.mkdir(parents=True)
        (macos.parent / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleExecutable': 'probe', 'CFBundleIdentifier': 'org.example.probe',
                                                                  'MNGContributionFolder': str(folder)}))
        source = root / 'probe.m'
        source.write_text(f"""#import <Foundation/Foundation.h>
#include "{HEADERS.get(game, 'totk_contrib_upload.h')}"
{contrib_file(game)}
int main(int argc, char **argv) {{
    @autoreleasepool {{
        NSString *path = contrib_file(@(argv[argc - 1]));
        printf("%s\\n%lu\\n", path.UTF8String, (unsigned long)totk_inbox_should_ask(path));
    }}
    return 0;
}}
""")
        include = ROOT / f'games/{game}/third_party/d2r_gfx/gfx/nvn'
        build = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Werror', '-DTOTK_CONTRIB_INBOX="http://127.0.0.1:9/v1/contrib"',
                                '-DTOTK_GAME_VERSION="1.0.0"', *DEFINES.get(game, game_define(game)), *FILES[game][1], f'-I{include}',
                                str(source), '-framework', 'Foundation', '-o', str(macos / 'probe')], capture_output=True, text=True)
        self.assertEqual(build.returncode, 0, build.stderr[-1500:])
        return macos / 'probe', data, folder

    def start(self, program, data):
        out = subprocess.run([str(program), str(data)], capture_output=True, text=True, timeout=60, check=True).stdout.splitlines()
        return Path(out[0]), out[1] == '1'

    @staticmethod
    def answer(path):
        return path.with_name(f'.{path.name}.upload')

    def test_every_launcher_with_this_function_is_here(self):
        having = {p.parts[-3] for p in ROOT.glob('games/*/app/launcher.m')
                  if not p.is_symlink() and 'static NSString *contrib_file' in p.read_text()}
        self.assertEqual(having, set(FILES))

    def test_the_answer_goes_along(self):
        for game in FILES:
            for said in ('auto', 'off'):
                with self.subTest(game=game, said=said):
                    program, data, folder = self.app(f'{game}') if said == 'auto' else (program, data, folder)
                    old = data / 'shader-list-contribution.txt'
                    self.answer(old).write_text(said + '\n')
                    path, asks = self.start(program, data)
                    self.assertEqual(path.parent.resolve(), folder.resolve())
                    self.assertEqual(self.answer(path).read_text().strip(), said)
                    self.assertFalse(asks)
                    self.answer(path).unlink()

    def test_a_later_answer_stays_and_no_answer_is_asked(self):
        for game in FILES:
            with self.subTest(game=game):
                program, data, folder = self.app(game)
                path, asks = self.start(program, data)
                self.assertTrue(asks)
                self.answer(data / 'shader-list-contribution.txt').write_text('auto\n')
                self.answer(path).write_text('off\n')
                path, asks = self.start(program, data)
                self.assertEqual((self.answer(path).read_text().strip(), asks), ('off', False))


if __name__ == '__main__':
    unittest.main()
