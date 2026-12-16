"""A failed build's error log to the site (tools/builder_jobs/build_errors.py; user 2026-12-13: "编译错误log … 自动上传到网站"):
cleaned of the player's name, volume names and anything as long as a key, off with build-errors-off, handed to curl
without waiting, never sent from a test's build."""
import json
from pathlib import Path
import tempfile
import unittest

from tools.builder_jobs import build_errors as be


class Clean(unittest.TestCase):
    def test_names_volumes_and_key_lengths_go(self):
        key = '0123456789abcdef0123456789ABCDEF'
        text = (f'/Users/alice/Library/Logs/x.log /Volumes/Alice Disk/games/TOTK.nsp header_key = {key}{key}\n'
                f'title key {key} sha {"a" * 64} shader 3b1f0c2d4e5f6a7b build 1.4.3')
        out = be.clean(text)
        for gone in ('alice', 'Alice Disk', key, key.lower(), 'a' * 64):
            self.assertNotIn(gone, out)
        self.assertIn('~/Library/Logs/x.log', out)
        self.assertIn('/Volumes/<volume>/games/TOTK.nsp', out)
        self.assertIn('shader 3b1f0c2d4e5f6a7b', out)   # 16 hex digits (a shader key, a title id) stay
        self.assertIn('1.4.3', out)

    def test_names_escaped_dashed_or_bare_go(self):
        """2026-12-14: eight reports on the site kept the player's name: a crash report's JSON escapes its slashes
        ("\\/Users\\/<name>\\/..."), and a tool's folder spells a path with dashes ("-Users-<name>-Library-...")."""
        text = ('"procPath" : "\\/Users\\/carol\\/Applications\\/Zelda.app\\/Contents\\/MacOS\\/TOTK"\n'
                '"path" : "\\/Volumes\\/Carol Disk\\/NS\\/build"\n'
                'log: /private/tmp/claude-501/-Users-carol-Library-Application-Support-x/run.log\n'
                'thread of Carol Jones on carol-mbp, user carol; caroline and carolyn stay\n')
        out = be.clean(text, names=['Carol Jones', 'carol', 'Carol', 'Jones'])
        for gone in ('carol', 'Carol', 'Jones', 'Carol Disk'):
            self.assertNotRegex(out, rf'(?<![A-Za-z]){gone}(?![A-Za-z])')
        self.assertIn('"~\\/Applications\\/Zelda.app', out)
        self.assertIn('\\/Volumes\\/<volume>\\/NS\\/build', out)
        self.assertIn('/claude-501/-Users-<user>-Library-Application-Support-x/run.log', out)
        self.assertIn('caroline and carolyn stay', out)

    def test_this_macs_user_goes_by_default(self):
        name = Path.home().name
        self.assertNotIn(name, be.clean(f'opened by {name} at -Users-{name}-Library and \\/Users\\/{name}\\/x'))


class Report(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        (self.dir / 'install-id.txt').write_text('f' * 32 + '\n')
        self.step = self.dir / 'shader-translate.log'
        self.step.write_text('line\n' * 20000 + 'error: /Users/bob/x failed\n')
        self.build = self.dir / 'builder-app.log'
        self.build.write_text('2/4 data\nerror\n')

    def fields(self, **kw):
        args = dict(game='totk', kind='full', message='build_app.py stopped at /Users/bob/work', detail='more',
                    step_log=str(self.step), build_log=self.build, work=self.dir, source='MNG Launcher', folder=self.dir)
        return be.report(**{**args, **kw})

    def test_fields(self):
        f = self.fields()
        self.assertEqual((f['install'], f['game'], f['kind'], f['source'], f['step']), ('f' * 32, 'totk', 'full', 'launcher', 'shader-translate'))
        self.assertEqual(f['message'], 'build_app.py stopped at ~/work')
        self.assertTrue(f['step_log'].endswith('error: ~/x failed\n'))
        self.assertLessEqual(len(f['step_log']), be.STEP_TAIL)
        self.assertTrue(f['step_log'].startswith('line\n'))   # cut at a line's start
        self.assertEqual(f['build_log'], '2/4 data\nerror\n')
        self.assertIsInstance(f['free_gb'], int)
        self.assertEqual(self.fields(source='the command line')['source'], 'cli')
        self.assertEqual(self.fields(step_log=None)['step_log'], '')

    def test_off(self):
        (self.dir / be.OFF_FILE).write_text('off\n')
        self.assertIsNone(self.fields())


class BuildJobSendsOnlyRealBuilds(unittest.TestCase):
    def test_the_failure_path(self):
        src = (Path(__file__).resolve().parents[1] / 'tools/builder_jobs/build_job.py').read_text()
        self.assertIn('if real_build and not cancelled.is_set():', src)
        self.assertIn('reported=reported', src)


if __name__ == '__main__':
    unittest.main()
