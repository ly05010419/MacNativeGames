"""A game this Mac can never start is said so before it is built (tools/mac_memory.py, 2026-12-22).

31 crash reports (26-29, 52, 53, 55, 60, 61, 507, 1254-1257, 1272-1282, 1284-1289) are Tears of the Kingdom NS2 and
Pokopia on Macs with 8 GB: each asks for one memory pool longer than the longest buffer Metal makes there (4096 MiB), so
it ended in the first seconds of every start, after the player had waited for the whole build."""
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

import build_app  # noqa: E402
from tools import folder_check, mac_memory  # noqa: E402
from tools.builder_jobs import build_job, classify  # noqa: E402
from tools.builder_jobs.events import Emitter  # noqa: E402

GIB = 1 << 30


def a_mac(limit, memory):
    """This Mac as one whose GPU makes buffers of up to `limit` bytes, with `memory` GB."""
    return mock.patch.multiple(mac_memory, buffer_limit=lambda: limit, memory_gb=lambda: memory)


class Rule(unittest.TestCase):
    def setUp(self):
        patch = mock.patch.dict(os.environ)
        patch.start()
        self.addCleanup(patch.stop)
        os.environ.pop(mac_memory.ANOTHER_MAC, None)

    def test_the_two_games_an_8_gb_mac_cannot_start(self):
        with a_mac(4 * GIB, 8):
            for game, size in (('tk2', '4512 MB'), ('pkp', '4361 MB')):
                en, zh = mac_memory.problem(game)
                for text in (en, zh):
                    self.assertIn(size, text)
                    self.assertIn('4096 MB', text)
                    self.assertIn('8 GB', text)
                self.assertIn('Closing other apps does not change that', en)
                self.assertIn('关掉别的程序也没有用', zh)
            for game in ('totk', 'botw', 'bw2', 'oot', 'dkb', 'eow', '', None):
                self.assertIsNone(mac_memory.problem(game), game)

    def test_a_mac_that_can(self):
        for limit in (int(8.88 * GIB), mac_memory.LARGEST_POOL['tk2']):   # an M6 with 16 GB; Metal makes one of just that length
            with a_mac(limit, 16):
                self.assertIsNone(mac_memory.problem('tk2'))
                self.assertIsNone(mac_memory.problem('pkp'))

    def test_a_mac_that_does_not_say_is_left_to_the_game(self):
        with a_mac(None, 8):
            self.assertIsNone(mac_memory.problem('tk2'))
        with a_mac(4 * GIB, None):
            en, zh = mac_memory.problem('tk2')
            self.assertNotIn('None', en + zh)

    def test_built_for_another_mac(self):
        with a_mac(4 * GIB, 8):
            os.environ[mac_memory.ANOTHER_MAC] = '1'
            self.assertIsNone(mac_memory.problem('tk2'))
            os.environ[mac_memory.ANOTHER_MAC] = '0'
            self.assertIsNotNone(mac_memory.problem('tk2'))

    def test_the_games_are_named_as_the_builds_name_them(self):
        for game, size in mac_memory.LARGEST_POOL.items():
            self.assertIn(game, build_app.APPS)
            self.assertGreater(size, 4 * GIB, 'a game that fits everywhere needs no line')

    @unittest.skipUnless(sys.platform == 'darwin', 'asks Metal')
    def test_this_macs_own_numbers(self):
        limit = mac_memory.buffer_limit()
        if limit is None:
            self.skipTest('no Metal device here (a CI machine)')
        self.assertGreaterEqual(limit, GIB)
        self.assertEqual(limit % 4096, 0)
        self.assertGreaterEqual(mac_memory.memory_gb(), 7)


class Callers(unittest.TestCase):
    def setUp(self):
        for patch in (mock.patch.dict(os.environ, {'MNG_LANG': 'en'}), a_mac(4 * GIB, 8)):
            patch.start()
            self.addCleanup(patch.stop)
        os.environ.pop(mac_memory.ANOTHER_MAC, None)

    def test_the_launcher_says_it_as_soon_as_the_files_are_dropped(self):
        for game, blocked in (('pkp', True), ('tk2', True), ('dkb', False), ('totk', False)):
            role = 'base' if game == 'totk' else 'ns2_dump'
            plan = classify.plan([classify.Item('/tmp/none', role, game)])
            said = [b for b in plan.blocks if 'one block of' in b]
            self.assertEqual(len(said), int(blocked), (game, plan.blocks))
            self.assertFalse(set(said) & set(plan.tool_blocks), 'installing something does not help')
        with mock.patch.dict(os.environ, {'MNG_LANG': 'zh-Hans'}):
            plan = classify.plan([classify.Item('/tmp/none', 'ns2_dump', 'pkp')])
            self.assertTrue(any('一整块 4361 MB' in b for b in plan.blocks), plan.blocks)

    def run_job(self, game, kind='express'):
        """build_job.run up to the start of the build, which is refused here; what it raised."""
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            command = ('update_runtime.py', [], tmp / 'work', tmp / 'A.app', kind, game)
            with mock.patch.object(build_job, 'command', return_value=command), \
                    mock.patch.object(folder_check, 'problems', return_value=[]), \
                    mock.patch.object(build_job, 'compiles_here', return_value=False), \
                    mock.patch.object(build_job.subprocess, 'Popen', side_effect=OSError('the build started')):
                try:
                    build_job.run({}, Emitter(io.StringIO()), tmp / 'history')
                except (build_job.Refused, OSError) as e:
                    return e
        return None

    def test_the_update_of_an_app_that_is_there(self):
        for kind in ('full', 'express', 'fast'):
            refused = self.run_job('tk2', kind)
            self.assertIsInstance(refused, build_job.Refused, kind)
            self.assertIn('one block of 4512 MB', str(refused))
        started = self.run_job('totk')
        self.assertNotIsInstance(started, build_job.Refused)
        self.assertIn('the build started', str(started))

    def test_a_refusal_is_told_and_is_not_an_error_report(self):
        with mock.patch.object(build_job, 'run', side_effect=build_job.Refused('this Mac cannot')), \
                tempfile.TemporaryDirectory() as folder, mock.patch.dict(os.environ, {'MNG_HOME': folder, 'HOME': folder}):
            events = io.StringIO()
            self.assertEqual(build_job.start({}, events, Path(folder) / 'history', source='the test'), 2)
            self.assertIn('this Mac cannot', events.getvalue())
            self.assertEqual([p for p in Path(folder).rglob('*') if 'build-errors' in str(p)], [])

    def test_build_app_says_it_and_how_to_build_for_another_mac(self):
        with self.assertRaisesRegex(build_app.BuildError, r'one block of 4512 MB.*MNG_BUILD_FOR_ANOTHER_MAC=1$'):
            build_app.check_memory('tk2')
        build_app.check_memory('totk')

    def test_build_app_checks_a_mac_app_before_it_writes(self):
        source = (ROOT / 'build_app.py').read_text()
        body = source[source.index('def main_ns2(args, dump):'):]
        body = body[:body.index('\ndef ')]
        self.assertIn('    if not device_app:\n        check_memory(v)\n', body)   # an iPad has its own limits
        self.assertLess(body.index('check_memory(v)'), body.index('prerequisites('))
        self.assertLess(body.index('check_memory(v)'), body.index('prepare_work('))

    def test_the_guides_say_it(self):
        self.assertIn('Pokopia do not start on a Mac with 8 GB', (ROOT / 'docs/install.md').read_text())
        self.assertIn('Pokopia 在 8 GB 的 Mac 上开不了', (ROOT / 'docs/install.zh-CN.md').read_text())


if __name__ == '__main__':
    unittest.main()
