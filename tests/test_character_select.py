"""OoT Character Select with one click (tools/builder_jobs/character_select.py; user 2026-12-07): the pinned download is
the only one taken, the zip cannot write outside its folder, only the RomFS files the mod's tool reads are taken out of
the work folder's image and each is checked, the tool's counter reaches the window, and the Launcher's job starts it
only for an Ocarina of Time app that takes an update. No game data and no download here: made-up bytes only."""
import hashlib
import io
import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))

from tools.builder_jobs import build_job, character_select as cs  # noqa: E402


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(__import__('shutil').rmtree, self.tmp, True)


class Download(Base):
    def fake_curl(self, payload):
        """A curl that writes payload to its -o file."""
        data = self.tmp / 'payload'
        data.write_bytes(payload)
        script = self.tmp / 'curl'
        script.write_text(f'#!/bin/sh\nwhile [ "$1" != "-o" ]; do shift; done\ncp "{data}" "$2"\n')
        script.chmod(script.stat().st_mode | stat.S_IEXEC)
        return str(script)

    def test_a_file_that_is_not_the_pinned_release_is_refused_and_removed(self):
        target = self.tmp / 'cache/x.zip'
        with patch.dict(cs.PIN, size=5, sha256='00' * 32):
            with self.assertRaisesRegex(cs.Failed, 'SHA-256 differs'):
                cs.download(target, self.tmp / 'd.log', curl=self.fake_curl(b'hello'))
        self.assertEqual(list(target.parent.iterdir()), [])

    def test_the_pinned_release_is_taken_and_kept(self):
        payload = b'the release'
        pin = dict(size=len(payload), sha256=hashlib.sha256(payload).hexdigest())
        target = self.tmp / 'cache/x.zip'
        with patch.dict(cs.PIN, **pin):
            cs.download(target, self.tmp / 'd.log', curl=self.fake_curl(payload))
            self.assertEqual(target.read_bytes(), payload)
            cs.download(target, self.tmp / 'd.log', curl='/nonexistent')   # kept: no second download
        self.assertIn('kept', (self.tmp / 'd.log').read_text())

    def test_a_failed_download_says_github_may_be_unreachable(self):
        script = self.tmp / 'curl'
        script.write_text('#!/bin/sh\nexit 7\n')
        script.chmod(0o755)
        with self.assertRaisesRegex(cs.Failed, 'China'):
            cs.download(self.tmp / 'x.zip', self.tmp / 'd.log', curl=str(script))

    def test_the_pin_is_the_release_the_readme_names(self):
        self.assertEqual(cs.PIN['sha256'], '75cd9a4c71645d1abcf7151fc074df1922af3f9db0b31a3c383eaf7d2497620b')
        self.assertTrue(cs.PIN['url'].startswith('https://github.com/snaildev99/OoT-Character-Select/releases/download/'))


class Unpack(Base):
    def zip(self, names):
        path = self.tmp / 'r.zip'
        with zipfile.ZipFile(path, 'w') as z:
            for name in names:
                z.writestr(name, b'x')
        return path

    def test_only_the_tool_and_the_mod_folder_come_out(self):
        top = cs.PIN['top']
        tool, mod = cs.unpack(self.zip([f'{top}/build-from-your-game/player.py', f'{top}/build-from-your-game/recipes.json',
                                        f'{top}/build-from-your-game/build-from-your-game.exe', f'{top}/INSTALL.txt',
                                        f'{top}/mods/OoT Character Select/exefs/A.ips']), self.tmp / 'out')
        self.assertTrue((tool / 'player.py').is_file())
        self.assertFalse((tool / 'build-from-your-game.exe').exists())
        self.assertFalse((self.tmp / 'out/INSTALL.txt').exists())
        self.assertTrue((mod / 'exefs/A.ips').is_file())

    def test_a_path_out_of_the_folder_is_refused(self):
        with self.assertRaisesRegex(cs.Failed, 'outside'):
            cs.unpack(self.zip([f'{cs.PIN["top"]}/../evil.py']), self.tmp / 'out')
        with self.assertRaisesRegex(cs.Failed, 'outside'):
            cs.unpack(self.zip(['other/x.py']), self.tmp / 'out')


class Sources(Base):
    def image(self, files):
        """romfs.bin and index.json as the build writes them (path, offset, size, sha256)."""
        folder, blob, rows = self.tmp / 'romfs', b'', []
        folder.mkdir()
        for path, data in files.items():
            rows.append({'path': path, 'offset': len(blob), 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()})
            blob += data + b'\0' * 3
        (folder / 'romfs.bin').write_bytes(blob)
        (folder / 'index.json').write_text(json.dumps({'files': rows}))
        return folder

    def test_the_files_the_recipes_read_and_the_dictionary(self):
        recipes = {'files': [{'kind': 'patch', 'sources': [['Model/a.bfres.zs', 1, 'x'], ['Model/b.bfres.zs', 2, 'y']]},
                             {'kind': 'colour', 'source': ['Tex/c.bntx.zs', 3, 'z']}]}
        self.assertEqual(cs.sources_wanted(recipes), ['Model/a.bfres.zs', 'Model/b.bfres.zs', 'Pack/ZsDic.pack.zs',
                                                      'Tex/c.bntx.zs'])

    def test_each_file_is_taken_out_and_checked(self):
        romfs = self.image({'Pack/ZsDic.pack.zs': b'dict', 'Model/a.bfres.zs': b'model', 'Other/x': b'not wanted'})
        cs.take_sources(romfs, ['Model/a.bfres.zs', 'Pack/ZsDic.pack.zs'], self.tmp / 'out', self.tmp / 's.log')
        self.assertEqual((self.tmp / 'out/Model/a.bfres.zs').read_bytes(), b'model')
        self.assertFalse((self.tmp / 'out/Other').exists())
        self.assertIn('taken 2/2 files', (self.tmp / 's.log').read_text())

    def test_a_damaged_image_or_another_game_is_refused(self):
        romfs = self.image({'Pack/ZsDic.pack.zs': b'dict'})
        with self.assertRaisesRegex(cs.Failed, '1.1.1'):
            cs.take_sources(romfs, ['Model/missing.bfres.zs'], self.tmp / 'out', self.tmp / 's.log')
        (romfs / 'romfs.bin').write_bytes(b'DICT')
        with self.assertRaisesRegex(cs.Failed, 'not the checked one'):
            cs.take_sources(romfs, ['Pack/ZsDic.pack.zs'], self.tmp / 'out', self.tmp / 's.log')
        (romfs / 'romfs.bin').unlink()   # report 2421 (2027-01-01): "[Errno 2]" and a path
        with self.assertRaisesRegex(cs.Failed, 'Build Ocarina of Time once more'):
            cs.take_sources(romfs, ['Pack/ZsDic.pack.zs'], self.tmp / 'out', self.tmp / 's.log')


class Models(Base):
    def tool(self, body):
        folder = self.tmp / 'tool'
        folder.mkdir()
        (folder / 'player.py').write_text(body)
        return folder

    def test_its_counter_reaches_the_window(self):
        tool = self.tool('print("Making 2 files")\nprint("  1 of 2 (0 s)")\nprint("  2 of 2 (1 s)")\n')
        cs.make_models(sys.executable, tool, self.tmp, self.tmp, self.tmp / 'm.log')
        text = (self.tmp / 'm.log').read_text()
        self.assertIn('made 2/2 files', text)
        from tools.builder_jobs.build_job import _COUNT
        self.assertEqual(_COUNT.findall(text)[-1], ('2', '2'))

    def test_a_failure_of_the_tool_stops_the_install(self):
        tool = self.tool('import sys\nprint("  FAILED Model/x: not the one of game version 1.1.1")\nsys.exit(1)\n')
        with self.assertRaisesRegex(cs.Failed, '1.1.1'):
            cs.make_models(sys.executable, tool, self.tmp, self.tmp, self.tmp / 'm.log')


class Job(unittest.TestCase):
    def test_an_installed_ocarina_app_runs_the_script(self):
        up = {'game': 'oot', 'kind': 'express', 'work': '/w/oot', 'reason': ''}
        with patch.object(build_job, 'express_plan', return_value=up):
            script, argv, work, app, kind, game = build_job.command({'install': 'character-select', 'app': '/A.app'})
        self.assertEqual((script, argv, kind, game), (build_job.CHARACTER_SELECT, ['/A.app', '--work', '/w/oot'],
                                                      'mod-install', 'oot'))
        self.assertTrue(build_job.CHARACTER_SELECT.is_file())

    def test_another_game_or_an_app_that_needs_a_full_build_is_refused(self):
        with patch.object(build_job, 'express_plan', return_value={'game': 'totk', 'kind': 'express', 'work': '/w'}):
            with self.assertRaises(build_job.Refused):
                build_job.command({'install': 'character-select', 'app': '/A.app'})
        with patch.object(build_job, 'express_plan', return_value={'game': 'oot', 'kind': 'full', 'reason': 'chain'}):
            with self.assertRaisesRegex(build_job.Refused, 'chain'):
                build_job.command({'install': 'character-select', 'app': '/A.app'})

    def test_its_python_environment_is_the_carried_one(self):
        from tools.deps import offline, pins
        self.assertIn(cs.ENVIRONMENT, pins.PYTHON_ENVIRONMENTS)
        self.assertIn(cs.ENVIRONMENT, offline.CARRIED_ENVIRONMENTS)


if __name__ == '__main__':
    unittest.main()
