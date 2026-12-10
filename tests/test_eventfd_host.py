"""The offline host's nn::socket eventfd (shared/runtime/eventfd_host.h), compiled without game files."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(sys.platform == 'darwin', 'the host waits use pthread_cond_timedwait_relative_np (macOS)')
class EventfdHost(unittest.TestCase):
    def test_eventfd_semantics(self):
        """An eventfd is a counter on the console's bsd service, not a network object, so it works offline. Tears of the
        Kingdom NS2's porter NRO aborts when EventFd fails (no event-loop backend, 2026-12-10); its reads treat errno 11
        as nothing to read."""
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required for the native eventfd regression')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'test-eventfd-host'
            build = subprocess.run(
                [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-pthread',
                 str(ROOT / 'tests/test_eventfd_host.c'), '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('31 eventfd host cases', result.stdout)

    def test_offline_host_answers_eventfds_and_keeps_sockets_down(self):
        """EventFd, EventFdRead, EventFdWrite, Poll, Close, Read and Write reach the host eventfd; a poll without an
        eventfd and every network socket call still fail with ENETDOWN."""
        source = (ROOT / 'shared/runtime/offline_host.c').read_text()
        self.assertIn('#include "eventfd_host.h"', source)
        for name, host in (('_ZN2nn6socket7EventFdEmNS0_12EventFdFlagsE', 'socket_eventfd'),
                           ('_ZN2nn6socket11EventFdReadEiPm', 'socket_eventfd_read'),
                           ('_ZN2nn6socket12EventFdWriteEim', 'socket_eventfd_write'),
                           ('_ZN2nn6socket4PollEP6pollfdmi', 'socket_poll'),
                           ('_ZN2nn6socket5CloseEi', 'socket_close'),
                           ('_ZN2nn6socket4ReadEiPvm', 'socket_read'),
                           ('_ZN2nn6socket5WriteEiPKvm', 'socket_write')):
            self.assertIn(f'{{"{name}", {host}}}', source, name)
        self.assertIn('{"_ZN2nn6socket7ConnectEiPK8sockaddrj", socket_down}', source)
        # The games number errno as Linux does (the SDK's musl strerror table, Tears of the Kingdom NS2 sdk+0xc009b0):
        # ENETDOWN is 100 there, and a failed call now writes it into the game's own errno too.
        self.assertIn('#define SOCKET_ENETDOWN 100\n', source)
        self.assertIn('if (guest_errno) *guest_errno() = error;', source)


if __name__ == '__main__':
    unittest.main()
