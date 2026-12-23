"""A window that is out goes on with newer code (user 2026-12-22: "以后更新 我们只更新代码 … 除非launcher有更新 才更新launcher"): a code
update changes what answers MNG Launcher's window, not the window. So the window without its views (window_questions.swift)
asks today's code all it ever asks and reads each answer as its pages do, on a made-up Mac (_window.py).

MNG_WINDOW_SOURCES=<folder> tries another window with this code: Reports.swift, Questions.swift and window_questions.swift of a
Launcher that is out. A change that fails here breaks a page of that Launcher: keep what it asks and reads, add beside it."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

from _repos import MAC

SWIFT = MAC / 'Sources/MNGBuilder'
HERE = Path(__file__).resolve().parent
OTHER = os.environ.get('MNG_WINDOW_SOURCES')
WINDOW = [Path(OTHER) / name for name in ('Reports.swift', 'Questions.swift', 'window_questions.swift')] if OTHER else [
    SWIFT / 'Reports.swift', SWIFT / 'Questions.swift', HERE / 'window_questions.swift']

# What the code fills no more, meant so: {"Type.field": what a window that is out shows without it}
GONE = {}

# The conversation after a change of a page's code. A: its actions (real: as they are), state: what the window gets of it
CHANGED = '''
import sys
import _window
from tools.builder_jobs import tabs
from tools.builder_jobs.tab_{page} import ACTIONS as A
real = dict(A)
def state(ctx, **args):
    return tabs.jsonable(real['state'](ctx, **args))
{change}
_window.main(*sys.argv[1:])
'''


class TheWindowAsks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        swiftc = shutil.which('swiftc')
        if not swiftc:
            raise unittest.SkipTest('no swiftc on this Mac')
        folder = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.addClassCleanup(folder.cleanup)
        cls.root = Path(folder.name)
        built = subprocess.run([swiftc, '-swift-version', '5', '-o', str(cls.root / 'window'), *map(str, WINDOW)],
                               capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stderr)
        with ThreadPoolExecutor() as pool:
            cls.said = dict(zip(('zh', 'en'), pool.map(cls.talk, ('zh', 'en'))))

    @classmethod
    def talk(cls, language, *parts, code=None):
        """All that _window.py says of a conversation in this language (its parts; `code` is run in its place)."""
        folder = Path(tempfile.mkdtemp(dir=cls.root))
        (folder / 'home').mkdir()
        done = subprocess.run([sys.executable, '-B', *(['-c', code] if code else [str(HERE / '_window.py')]), str(folder),
                               str(cls.root / 'window'), *parts], capture_output=True, text=True, cwd=HERE,
                              env={**{k: v for k, v in os.environ.items() if not k.startswith(('MNG_', 'TOTK_', 'OOT_'))},
                                   'HOME': str(folder / 'home'), 'MNG_LANG': language, 'PYTHONDONTWRITEBYTECODE': '1'})
        if done.returncode:
            raise AssertionError(done.stderr)
        return json.loads(done.stdout.splitlines()[-1])

    def test_every_answer_is_one_the_window_reads(self):
        for language, said in self.said.items():
            self.assertEqual(said['problems'], [], language)

    def test_every_value_the_window_shows_was_seen(self):
        """One that is optional reads as nothing when the code calls it something else: only an answer that has it shows it is right."""
        for language, said in self.said.items():
            self.assertEqual([name for name in said['never'] if name not in GONE], [], language)

    def test_a_change_the_window_cannot_follow_is_noticed(self):
        changes = {   # (page, change): what is said of it
            ('saves', "A['state'] = lambda c, **a: {k: v for k, v in state(c, **a).items() if k != 'root_line'}"): 'root_line',
            ('saves', "A['state'] = lambda c, **a: {**state(c, **a), 'running': 'no'}"): 'running',
            ('saves', "A['show'] = A.pop('reveal')"): "no action 'reveal'",
            ('saves', "A['restore'] = lambda c, backup, plan: real['restore'](c, backup, plan)"): "'plan_id'",
            ('mods', "A['state'] = lambda c, **a: {k: v for k, v in state(c, **a).items() if k != 'offer'}"): 'ModsState.offer',
            ('mods', "A['state'] = lambda c, **a: {**state(c, **a), 'labels': {'apply_now': 'Apply'}}"): 'no text "apply"',
        }
        with ThreadPoolExecutor() as pool:
            found = pool.map(lambda c: self.talk('en', c[0], code=CHANGED.format(page=c[0], change=c[1])), changes)
            for (change, words), said in zip(changes.items(), found):
                self.assertIn(words, ' '.join(said['problems'] + said['never']), change)

    @unittest.skipIf(OTHER, 'of the window of this checkout')
    def test_all_the_window_can_ask_is_asked(self):
        questions = WINDOW[1].read_text()
        ask = questions[questions.index('\nenum Ask {'):]
        ask = ask[:ask.index('\n}\n')]
        self.assertEqual(set(re.findall(r'\n    static func (\w+)\(', ask)) - set(re.findall(r'\bAsk\.(\w+)\(', WINDOW[2].read_text())), set())
        asked = {tuple(a[1:3]) if a[0] == 'tab' else a[0] for a in self.said['en']['asked']}
        self.assertEqual(asked, set(re.findall(r'Question\("(\w+)", "(\w+)"', ask)) | set(re.findall(r'Question\(\["(\w+)"', ask)))

    @unittest.skipIf(OTHER, 'of the window of this checkout')
    def test_the_window_starts_a_job_only_through_ask(self):
        """A job started beside it would be one no test asks of newer code. `news`, `code` and the script are programs of
        the Launcher itself (bundled_job.py, launcher_update.py), which are out together with its window."""
        starts = {(path.stem, start) for path in SWIFT.glob('*.swift')
                  for start in re.findall(r'\bJob(?:\.collect)?\((\[?"?\w+)', path.read_text())}
        self.assertEqual(starts, {('Jobs', 'arguments'), ('Model', 'question'), ('Model', 'Ask'), ('UsageStats', 'Ask'),
                                  ('CodeUpdate', '["news'), ('CodeUpdate', '["code'), ('LauncherUpdate', 'script')})


if __name__ == '__main__':
    unittest.main()
