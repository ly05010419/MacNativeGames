"""A Python started with -I ignores PYTHONDONTWRITEBYTECODE, so from a released Launcher it writes .pyc files into the
signed app and breaks its seal (Launcher 1.1.4's verification: 107 new files from one `python -I -m pip --version`, none
with -I -B). Every Python command the Launcher's code runs with -I therefore also says -B.

The Launcher's jobs set that variable; a player who types build_app.py, update_runtime.py or shader_update.py (docs/install.md)
does not, and a work folder the Launcher made runs the Python inside the signed app. On 2026-12-22 one update_runtime.py
by hand left three files there and `codesign --verify --strict` refused the installed Launcher. The commands in the
repository's root therefore say it themselves, first."""
import ast
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))


def runs_python(node):
    """Whether a command list's first item is a Python: sys.executable, a variable named python, or python(...)."""
    if isinstance(node, ast.Attribute):
        return node.attr == 'executable'
    if isinstance(node, ast.Name):
        return 'python' in node.id.lower()
    if isinstance(node, ast.Call):
        return runs_python(node.func) or (isinstance(node.func, ast.Attribute) and node.func.attr == 'python')
    return False


def missing_b(source):
    out = []
    for node in ast.walk(ast.parse(source)):
        if not isinstance(node, ast.List) or len(node.elts) < 2 or not runs_python(node.elts[0]):
            continue
        flags = [e.value for e in node.elts[1:3] if isinstance(e, ast.Constant)]
        if flags[:1] == ['-I'] and '-B' not in flags:
            out.append(node.lineno)
    return out


class PythonNeverWritesIntoTheApp(unittest.TestCase):
    def test_the_check_finds_the_problem(self):
        self.assertEqual(missing_b("import sys\na = [sys.executable, '-I', 'x.py']\n"), [2])
        self.assertEqual(missing_b("a = [python(f), '-I', '-m', 'pip']\n"), [1])
        self.assertEqual(missing_b("import sys\na = [sys.executable, '-I', '-B', 'x.py']\n"), [])
        self.assertEqual(missing_b("a = ['-I', src]\nb = [clang, '-I', src]\n"), [])

    def test_every_command_says_B(self):
        from tools.builder_jobs.repo import GAME_FOLDERS
        carried = sorted({f'games/{folder}' for folders in GAME_FOLDERS.values() for folder in folders})
        files = subprocess.run(['git', '-C', str(REPO), 'ls-files', 'tools', 'build_app.py', 'update_runtime.py',
                                'shader_update.py', *carried], capture_output=True, text=True, check=True)
        found = {}
        for name in files.stdout.splitlines():
            if name.endswith('.py') and (REPO / name).is_file():
                lines = missing_b((REPO / name).read_text())
                if lines:
                    found[name] = lines
        self.assertEqual(found, {})


# argv: a script, run as a command with --help; then the Python it could have started, as a build starts dozens. Both with -S:
# the Python MNG Launcher carries forbids itself bytecode in its sitecustomize (launcher/make_app.py), and under it nothing
# would be seen here, whatever a command does
AS_A_COMMAND = """
import runpy, subprocess, sys
sys.argv = [sys.argv[1], '--help']
try: runpy.run_path(sys.argv[0], run_name='__main__')
except SystemExit as end: assert not end.code, end.code
subprocess.run([sys.executable, '-S', '-c', 'import wave'], check=True)
"""


class CommandsAPlayerTypes(unittest.TestCase):
    def written(self, script):
        """The bytecode a run leaves behind; PYTHONPYCACHEPREFIX sends it to a new, empty folder instead of beside the code."""
        with tempfile.TemporaryDirectory() as folder:
            env = {k: v for k, v in os.environ.items() if k != 'PYTHONDONTWRITEBYTECODE'}
            done = subprocess.run([sys.executable, '-S', '-c', AS_A_COMMAND, str(script)], cwd=REPO, capture_output=True, text=True,
                                  env={**env, 'PYTHONPYCACHEPREFIX': folder})
            self.assertEqual(done.returncode, 0, done.stderr)
            return {path.name.split('.')[0] for path in Path(folder).rglob('*.pyc')}

    def test_neither_they_nor_a_python_they_start_write_any(self):
        with tempfile.TemporaryDirectory() as folder:
            silent, plain = Path(folder) / 'silent.py', Path(folder) / 'plain.py'
            plain.write_text('import argparse\n')
            silent.write_text("import os, sys\nsys.dont_write_bytecode, os.environ['PYTHONDONTWRITEBYTECODE'] = True, '1'\n")
            before = self.written(silent)   # what Python and the lines above import before a script's first line
            self.assertLessEqual({'argparse', 'wave'}, self.written(plain) - before)   # the check sees both kinds
        commands = sorted(REPO.glob('*.py'))
        self.assertLessEqual({'build_app.py', 'update_runtime.py', 'shader_update.py'}, {c.name for c in commands})
        for command in commands:
            with self.subTest(command=command.name):
                self.assertEqual(self.written(command) - before, set())


if __name__ == '__main__':
    unittest.main()
