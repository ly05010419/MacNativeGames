"""The disks of a build's work folder and app folder are tried before the build starts (tools/folder_check.py). Three
Breath of the Wild builds of 2026-12-14 on an exFAT disk (reports 64-66) stopped a minute into the shader seed with
"OSError: [Errno 45] Operation not supported" (the translation cache's hard links), and an app signed on such a disk does
not verify. The checks make a hard link and set an extended attribute themselves; the last test does it on a real exFAT
disk image."""
import errno
import io
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

import build_app  # noqa: E402
from tools import folder_check  # noqa: E402
from tools.builder_jobs import build_job  # noqa: E402
from tools.builder_jobs.events import Emitter  # noqa: E402


class Probe(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)   # first in, last out: after what a test adds (a mode put back)
        self.root = Path(self.tmp.name)

    def test_a_mac_disk_does_both_and_nothing_is_left(self):
        self.assertEqual(folder_check.lacks(self.root), [])
        self.assertEqual(folder_check.problems(self.root / 'w', self.root / 'Game.app'), [])
        self.assertEqual(list(self.root.iterdir()), [])

    def test_a_disk_without_hard_links_says_so_with_its_type(self):
        def refuse(*_):
            raise OSError(errno.ENOTSUP, 'Operation not supported')
        with mock.patch.object(folder_check.os, 'link', refuse), \
                mock.patch.object(folder_check, 'filesystem', return_value='exfat'):
            self.assertEqual(folder_check.lacks(self.root), [folder_check.LINKS])
            en, zh = folder_check.problem(self.root / 'build/botw', 'work')
            self.assertIsNone(folder_check.problem(self.root, 'app'), 'an app needs no hard links')
        self.assertIn('exfat', en)
        self.assertIn('hard links', en)
        self.assertIn('APFS or Mac OS Extended', en)
        self.assertIn('硬链接', zh)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_attributes_kept_in_a_dot_underscore_file_are_found(self):
        def beside(path):   # what exFAT and FAT do: the attribute in "._<name>" (measured 2026-12-14)
            Path(path).with_name('._' + Path(path).name).write_bytes(b'\0\x05\x16\x07')
            return True
        with mock.patch.object(folder_check, '_set_attribute', beside):
            self.assertEqual(folder_check.lacks(self.root), [folder_check.ATTRIBUTES])
            found = folder_check.problems(self.root / 'w', self.root / 'Game.app')
        self.assertEqual(len(found), 2)
        self.assertIn('signed there does not verify', found[1][0])
        self.assertEqual(list(self.root.iterdir()), [])

    def test_a_work_folder_yet_to_be_made_is_tried_where_it_will_be(self):
        work = self.root / 'not yet' / 'build' / 'botw'
        self.assertEqual(folder_check.existing(work), self.root)
        self.assertEqual(folder_check.lacks(work), [])
        self.assertFalse((self.root / 'not yet').exists())

    def test_a_folder_it_cannot_write_is_left_to_the_build(self):
        locked = self.root / 'locked'
        locked.mkdir()
        locked.chmod(0o555)
        self.addCleanup(locked.chmod, 0o755)
        if os.access(locked, os.W_OK):
            self.skipTest('running as a user who writes anywhere')
        self.assertEqual(folder_check.lacks(locked), [])

    def test_the_type_of_a_mac_disk(self):
        self.assertIn(folder_check.filesystem(self.root), ('apfs', 'hfs'))

    def test_the_disks_line_names_each_folders_disk(self):
        """The first line of a build's log (MNG Launcher's build job), which a failed build's report sends whole: the
        site's reports 83 and 85 (2026-12-14) stopped writing into a work folder on an external disk and said only the
        space free there, not what kind of disk it was."""
        kind = folder_check.filesystem(self.root)
        self.assertRegex(folder_check.disks(self.root / 'not yet' / 'w', self.root / 'Game.app'),
                         rf'^disks: work folder {kind}, \d+ GB free; app folder {kind}, \d+ GB free$')
        self.assertRegex(folder_check.disks(self.root, None), rf'^disks: work folder {kind}, \d+ GB free$')
        self.assertEqual(folder_check.disks(None, None), 'disks: none')
        with mock.patch.object(folder_check, 'filesystem', return_value=''), \
                mock.patch.object(folder_check.shutil, 'disk_usage', side_effect=OSError(errno.EIO, 'Input/output error')):
            self.assertEqual(folder_check.disks(self.root, None),
                             'disks: work folder of an unknown type, free space unknown (Input/output error)')
        self.assertEqual(list(self.root.iterdir()), [])


class RealExFAT(unittest.TestCase):
    """An exFAT disk image made and mounted for the test (hdiutil, part of macOS), as a player's external disk."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)   # after the disk is detached (cleanups run last in, first out)
        root = Path(self.tmp.name)
        image = root / 'exfat.dmg'
        made = subprocess.run(['hdiutil', 'create', '-quiet', '-size', '8m', '-fs', 'ExFAT', '-volname', 'MNGCHECK', image],
                              capture_output=True, text=True)
        if made.returncode:
            self.skipTest(f'hdiutil create: {made.stderr.strip()}')
        mounts = root / 'mounts'
        mounts.mkdir()
        attached = subprocess.run(['hdiutil', 'attach', '-nobrowse', '-noverify', '-mountrandom', mounts, image],
                                  capture_output=True, text=True)
        if attached.returncode:
            self.skipTest(f'hdiutil attach: {attached.stderr.strip()}')
        self.disk = Path(re.findall(r'\t(/\S.*)$', attached.stdout, re.M)[-1])
        self.addCleanup(subprocess.run, ['hdiutil', 'detach', '-force', self.disk], capture_output=True)

    def test_an_exfat_disk_is_refused_for_the_work_folder_and_the_app(self):
        self.assertEqual(folder_check.filesystem(self.disk), 'exfat')
        self.assertEqual(sorted(folder_check.lacks(self.disk / 'build/botw')),
                         sorted([folder_check.LINKS, folder_check.ATTRIBUTES]))
        found = folder_check.problems(self.disk / 'build/botw', self.disk / 'Breath of the Wild.app')
        self.assertEqual([en.split(' is on ')[0] for en, _ in found],
                         [f'the work folder {self.disk / "build/botw"}', f"the app's folder {self.disk}"])
        self.assertEqual(sorted(p.name for p in self.disk.iterdir() if not p.name.startswith('.')), [])
        self.assertEqual([p.name for p in self.disk.iterdir() if p.name.startswith('.mng-disk-check-')], [])
        self.assertRegex(folder_check.disks(self.disk / 'build/botw', self.disk / 'Breath of the Wild.app'),
                         r'^disks: work folder exfat, \d+ GB free; app folder exfat, \d+ GB free$')


class Callers(unittest.TestCase):
    def test_the_launcher_refuses_before_the_build_starts(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            command = (None, [], tmp / 'work', tmp / 'A.app', 'full', 'botw')
            words = ('the work folder X is on a disk formatted exfat', '工作目录 X 所在的盘是 exfat 格式')
            with mock.patch.object(build_job, 'command', return_value=command), \
                    mock.patch.object(folder_check, 'problems', return_value=[words]) as tried, \
                    mock.patch.object(build_job.subprocess, 'Popen', side_effect=AssertionError('the build started')):
                with mock.patch.dict(os.environ, {'MNG_LANG': 'en'}), \
                        self.assertRaisesRegex(build_job.Refused, 'formatted exfat'):
                    build_job.run({}, Emitter(io.StringIO()), tmp / 'history')
                with mock.patch.dict(os.environ, {'MNG_LANG': 'zh-Hans'}), \
                        self.assertRaisesRegex(build_job.Refused, 'exfat 格式'):
                    build_job.run({}, Emitter(io.StringIO()), tmp / 'history')
            tried.assert_called_with(tmp / 'work', tmp / 'A.app')

    def test_every_job_that_writes_a_work_folder_is_checked(self):
        self.assertEqual(set(build_job.FOLDER_KINDS), {'full', 'express', 'fast', 'shaders', 'mod-install'})

    def test_build_app_says_it_in_english(self):
        with mock.patch.object(folder_check, 'problems', return_value=[('the work folder X is on exfat', '中文')]):
            with self.assertRaisesRegex(build_app.BuildError, '^the work folder X is on exfat$'):
                build_app.check_folders(Path('/w'), Path('/a/A.app'))

    def test_build_app_checks_before_it_writes(self):
        source = (ROOT / 'build_app.py').read_text()
        for name in ('def main(argv):', 'def main_ns2(args, dump):'):
            body = source[source.index(name):]
            body = body[:min(i for i in (body.find('\ndef '), body.find('\nif __name__'), len(body)) if i >= 0)]
            self.assertIn('check_folders(work, None if device_app else out)', body, name)
            self.assertLess(body.index('check_folders('), body.index('prepare_work('), name)


if __name__ == '__main__':
    unittest.main()
