"""A release is made with the Launcher's own environment (user 2026-11-25: "只用我们的 launcher里的 环境", "用测试保证 不是
记忆和规则"): the steps of a release that run porting code (tools/prebuilt.py, tools/deps/offline_pack.py,
tools/launcher_source.py) run on the pinned Python this Launcher carries (make_app.py PYTHON_URL), unpacked once into
the cache. Until 2026-11-25 make_app.build_python looked for python.org's or Homebrew's python3.14 and stopped a release
on a Mac without one ("the prebuilt programs need Python 3.14 (python.org)")."""
import inspect
import io
from pathlib import Path
import shutil
import sys
import tarfile
import tempfile
import unittest
from unittest import mock

from _repos import MAC, LREPO

sys.path.insert(0, str(MAC))
import make_app  # noqa: E402


def python_tar(path, marker=b'#!/bin/sh\n'):
    """What python-build-standalone's install_only archive looks like: everything under python/."""
    with tarfile.open(path, 'w:gz') as t:
        for name, data, mode in (('python/bin/python3.14', marker, 0o755), ('python/lib/python3.14/os.py', b'', 0o644)):
            member = tarfile.TarInfo(name)
            member.size, member.mode = len(data), mode
            t.addfile(member, io.BytesIO(data))
    return path


class BuildPython(unittest.TestCase):
    def setUp(self):
        self.cache = Path(tempfile.mkdtemp(prefix='launcher-build-python-'))
        self.addCleanup(shutil.rmtree, self.cache, True)
        self.archive = python_tar(self.cache / 'cpython.tar.gz')
        patcher = mock.patch.object(make_app, 'python_archive', side_effect=lambda cache: self.archive)
        self.asked = patcher.start()
        self.addCleanup(patcher.stop)

    def test_it_is_the_pinned_python_the_launcher_carries_unpacked_in_the_cache(self):
        python = Path(make_app.build_python(self.cache))
        self.assertTrue(python.is_file(), python)
        self.assertEqual(python.name, 'python3.14')
        self.assertEqual(self.cache, python.parents[3])   # <cache>/<folder>/python/bin/python3.14
        self.assertIn(make_app.PYTHON_SHA256[:16], python.parents[2].name)   # another pinned Python is another folder
        self.assertTrue(python.stat().st_mode & 0o111, 'not executable')
        self.asked.assert_called_once_with(self.cache)

    def test_it_is_unpacked_once(self):
        first = make_app.build_python(self.cache)
        with mock.patch.object(make_app.tarfile, 'open', side_effect=AssertionError('unpacked again')):
            self.assertEqual(make_app.build_python(self.cache), first)

    def test_a_half_made_folder_is_made_again(self):
        python = Path(make_app.build_python(self.cache))
        (python.parents[2] / '.ready').unlink()   # an interrupted unpacking
        python.write_bytes(b'broken')
        again = Path(make_app.build_python(self.cache))
        self.assertEqual(again, python)
        self.assertEqual(again.read_bytes(), b'#!/bin/sh\n')
        self.assertEqual([p.name for p in self.cache.iterdir() if p.name.startswith('.build-python-')], [], 'a staging folder was left')

    def test_no_python_of_the_machine_is_looked_for(self):
        source = inspect.getsource(make_app.build_python)
        for place in ('/usr/local/bin', '/opt/homebrew', 'Python.framework', 'shutil.which', 'sys.executable'):
            self.assertNotIn(place, source, f'build_python must not look at {place}')
        with mock.patch.object(make_app.shutil, 'which', side_effect=AssertionError('looked for a Python on the machine')):
            make_app.build_python(self.cache)

    def test_every_release_step_that_runs_porting_code_uses_it(self):
        source = (MAC / 'make_app.py').read_text()
        for step in ("'tools/prebuilt.py', 'build'", "'tools.deps.offline_pack', 'build'", "'tools/launcher_source.py'"):
            line = next(l for l in source.splitlines() if step in l)
            self.assertIn('build_python()', line, step)


if __name__ == '__main__':
    unittest.main()
