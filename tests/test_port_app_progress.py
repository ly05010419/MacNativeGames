"""What a port's build.py prints through tools/port_app/adapter is what MNG Launcher reads (tools/builder/progress.py):
a stage line and a heartbeat carry the time before them, or the Launcher takes them for plain log lines. From 2026-11-18
(37b8ba94, adapter.stage) to 2026-12-01 they had none, and no port built through the adapter (Animal Crossing, Echoes of
Wisdom, Odyssey and every port added since) showed its steps in the Launcher."""
import contextlib
import io
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))

from tools.builder import progress  # noqa: E402
from tools.port_app import adapter  # noqa: E402


def printed(call):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        call()
    return out.getvalue().splitlines()


class PortProgress(unittest.TestCase):
    def test_a_stage_is_a_stage_to_the_launcher(self):
        line, = printed(lambda: adapter.stage(3, 6, 'data: merging the RomFS'))
        event = progress.parse_line(line)
        self.assertIsInstance(event, progress.Stage)
        self.assertEqual((event.index, event.total, event.name), (3, 6, 'data'))

    def test_a_stage_said_directly_is_one_too(self):
        line, = printed(lambda: adapter.say('2/6 code: extracting'))
        self.assertIsInstance(progress.parse_line(line), progress.Stage)

    def test_a_heartbeat_is_a_heartbeat(self):
        line, = printed(lambda: adapter.say('   ... still running (3 min)'))
        event = progress.parse_line(line)
        self.assertIsInstance(event, progress.Heartbeat)
        self.assertEqual(event.minutes, 3)

    def test_other_lines_and_errors_are_left_as_they_are(self):
        for text in ('ERROR: the update is not 1.2.0', 'merging 3 files', '[12:00:01] 4/6 shaders: already stamped'):
            line, = printed(lambda t=text: adapter.say(t))
            self.assertEqual(line, text)
        self.assertIsInstance(progress.parse_line('ERROR: x'), progress.Failure)

    def test_without_the_time_the_launcher_would_not_see_it(self):
        # the check above means something: the parser itself ignores an unstamped stage line
        self.assertNotIsInstance(progress.parse_line('3/6 data: merging'), progress.Stage)


if __name__ == '__main__':
    unittest.main()
