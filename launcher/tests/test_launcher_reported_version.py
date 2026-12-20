"""A build error or crash report names the Launcher that sent it: a release by its version, a development build by its
commit (2026-12-13: the test Launcher's reports said "1.0", make_app.py's placeholder). LauncherVersion.swift, built alone."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parents[1]
SOURCE = HERE / 'Sources/MNGBuilder/LauncherVersion.swift'
MAIN = '''
print(LauncherVersion.reported(["CFBundleShortVersionString": "1.2.4", "MNGSourceCommit": "90d8d964abcdef"], release: true))
print(LauncherVersion.reported(["CFBundleShortVersionString": "1.0", "MNGSourceCommit": "90d8d964abcdef"], release: false))
print(LauncherVersion.reported(["CFBundleShortVersionString": "1.0"], release: false))
'''


class ReportedVersion(unittest.TestCase):
    def test_release_by_version_development_by_commit(self):
        swiftc = shutil.which('swiftc')
        if not swiftc:
            raise unittest.SkipTest('no swiftc on this Mac')
        with tempfile.TemporaryDirectory() as tmp:
            main = Path(tmp) / 'main.swift'
            main.write_text(MAIN)
            built = subprocess.run([swiftc, '-swift-version', '5', '-o', str(Path(tmp) / 'v'), str(SOURCE), str(main)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            out = subprocess.run([str(Path(tmp) / 'v')], capture_output=True, text=True, check=True).stdout
        self.assertEqual(out.splitlines(), ['1.2.4', 'dev 90d8d964', 'dev 1.0'])

    def test_jobs_pass_it_to_every_job(self):
        jobs = (HERE / 'Sources/MNGBuilder/Jobs.swift').read_text()
        self.assertIn('env["MNG_LAUNCHER_VERSION"] = LauncherVersion.reported(', jobs)


if __name__ == '__main__':
    unittest.main()
