"""The boot and loader checks (shared/scripts/verify_boot.py, verify_loader.py) and the Makefile's save / keyboard
negative controls run the game's runtime as tests, and their negative controls fail on purpose. A crash file names its
run's TOTK_SLOT_OWNER (runtime/crash_log.h) and MNG Launcher sends only the player's, owner user or none
(tools/builder_jobs/error_reports.py). verify_boot.py ran unmarked, and its identity control reached the site as a
player's crash (2026-12-14: totk-native-v143, "guest nnMain address identity changed" after 0.1 s, no output): every
run of these checks is now a test's."""
import ast
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / 'shared/scripts'

# The runtime as the two scripts run it (argv: the module folder, the mode): each run's mode and owner into $VERIFY_RUNS
FAKE_RUNTIME = r'''#!/bin/sh
printf '%s %s\n' "$2" "${TOTK_SLOT_OWNER-}" >> "$VERIFY_RUNS"
case "$2" in
  boot) cat "$(dirname "$0")/boot.err" >&2
        printf '{"status": "pass", "original_nnMain_return_pc": "0xe995c4"}\n' ;;
  probe-identity-negative) echo 'guest nnMain address identity changed' >&2; exit 1 ;;
  probe) if [ "$1" = rewritten/v0 ]; then
           printf '{"status": "pass", "calls": 4000, "threads": 4, "modules": [{"relative": 1, "symbolic": 0}]}\n'
         else
           echo 'image SHA256 differs' >&2; exit 1
         fi ;;
esac
'''


def milestones():
    """verify_boot.py's expected startup milestones, read from the script so the stand-in follows it."""
    for node in ast.walk(ast.parse((SCRIPTS / 'verify_boot.py').read_text())):
        if isinstance(node, ast.Assign) and getattr(node.targets[0], 'id', '') == 'expected':
            return ast.literal_eval(node.value)
    raise AssertionError('verify_boot.py has no expected milestones')


@unittest.skipUnless(os.name == 'posix', 'a shell script stands in for the runtime')
class ChecksRunAsTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.root)
        for name in ('build', 'analysis', 'rewritten/v0', 'scripts'):
            (self.root / name).mkdir(parents=True)
        runtime = self.root / 'build/totk-native'
        runtime.write_text(FAKE_RUNTIME)
        runtime.chmod(runtime.stat().st_mode | stat.S_IXUSR)
        lines = [f'[totk] {m}' + (' state=2 init_array_count=1' if re.fullmatch(r'RETURN \w+ DT_INIT', m) else '')
                 for m in milestones()]
        (self.root / 'build/boot.err').write_text('\n'.join(lines) + '\n')
        (self.root / 'analysis/runtime-layout.json').write_text(json.dumps([{'relocs': [0]}]))
        (self.root / 'rewritten/v0/main.patched.bin').write_bytes(bytes(16))
        self.runs = self.root / 'runs.txt'

    def check(self, script, owner=None):
        """Run a copy of the script in this folder (its root is the script's parent's parent): [(mode, owner), ...]."""
        shutil.copy2(SCRIPTS / script, self.root / 'scripts' / script)
        env = {k: v for k, v in os.environ.items() if k != 'TOTK_SLOT_OWNER'}
        env['VERIFY_RUNS'] = str(self.runs)
        if owner is not None:
            env['TOTK_SLOT_OWNER'] = owner
        done = subprocess.run([sys.executable, '-I', '-B', str(self.root / 'scripts' / script)], env=env,
                              capture_output=True, text=True, timeout=60)
        self.assertEqual(done.returncode, 0, done.stderr[-2000:])
        return [tuple(line.split(' ', 1)) for line in self.runs.read_text().splitlines()]

    def test_every_run_of_the_boot_check_is_a_tests(self):
        self.assertEqual(self.check('verify_boot.py'),
                         [('boot', 'verify-boot'), ('boot', 'verify-boot'), ('probe-identity-negative', 'verify-boot')])

    def test_every_run_of_the_loader_check_is_a_tests(self):
        self.assertEqual(self.check('verify_loader.py'), [('probe', 'verify-loader'), ('probe', 'verify-loader')])

    def test_an_agents_own_owner_is_kept(self):
        self.assertEqual({owner for _, owner in self.check('verify_boot.py', owner='claude')}, {'claude'})

    def test_a_player_owner_is_not_kept(self):
        self.assertEqual({owner for _, owner in self.check('verify_boot.py', owner='user')}, {'verify-boot'})


class MakefileNegativeControls(unittest.TestCase):
    def test_a_negative_control_of_the_runtime_is_a_tests(self):
        """make probe-save / probe-swkbd run build/totk-native with TOTK_PROBE_NEGATIVE, which must fail."""
        found = 0
        for makefile in sorted(ROOT.glob('games/*/Makefile')):
            for number, line in enumerate(makefile.read_text().splitlines(), 1):
                if 'TOTK_PROBE_NEGATIVE=' in line and re.search(r'build/totk-native\S* ', line):
                    found += 1
                    self.assertIn('TOTK_SLOT_OWNER=', line, f'{makefile.relative_to(ROOT)}:{number}')
        self.assertGreater(found, 0)


if __name__ == '__main__':
    unittest.main()
