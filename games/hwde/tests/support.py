#!/usr/bin/env python3
"""What hwde's tests need from unittest: a temporary folder, the captured output, a patch that undoes
itself, and a writable copy of the ABI pins with the gate pointed at it.

These three files were pytest once and nothing in the repository ran them: the gate is
`unittest discover -s tests`, and every other game here writes unittest. This is the small scaffolding that
replaced the fixtures; `tests/test_hwde_source.py` runs the folder from the root suite.
"""
import contextlib
import io
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parents[1]
sys.path.insert(0, str(GAME / 'scripts'))


class Case(unittest.TestCase):
    """A temporary folder per test, the output printed during it, and patches that undo themselves."""

    def setUp(self):
        self._dir = tempfile.TemporaryDirectory()
        self.addCleanup(self._dir.cleanup)
        self.tmp = Path(self._dir.name)
        self._out = io.StringIO()
        self._capture = contextlib.redirect_stdout(self._out)
        self._capture.__enter__()
        self.addCleanup(self._capture.__exit__, None, None, None)

    def printed(self):
        """Everything printed since this test started, as pytest's capsys would give it."""
        return self._out.getvalue()

    def patch(self, target, name, value):
        patcher = mock.patch.object(target, name, value)
        patcher.start()
        self.addCleanup(patcher.stop)
        return value

    @staticmethod
    def load(name):
        return json.loads((GAME / 'assets' / name).read_text())


class PinCase(Case):
    """A writable copy of assets/nvn-abi.json with abi_gate reading it, so a test can shape the pins
    without touching the ones in the tree."""

    def setUp(self):
        super().setUp()
        import abi_gate
        self.abi_gate = abi_gate
        self.pins_path = self.tmp / 'nvn-abi.json'
        shutil.copy2(GAME / 'assets/nvn-abi.json', self.pins_path)
        self.patch(abi_gate, 'PINS', self.pins_path)

    def read_pins(self):
        return json.loads(self.pins_path.read_text())

    def write_pins(self, data):
        self.pins_path.write_text(json.dumps(data, indent=1) + '\n')
        return self.pins_path

    def all_confirmed(self, pins):
        """Every type's size confirmed and justified, so only the thing under test is left unconfirmed."""
        for entry in pins['types'].values():
            entry['game_size'] = entry['header_size']
            entry['status'] = 'confirmed'
            entry['justification'] = 'test fixture'
        pins['required_api'] = {'value': None, 'status': 'not_queried', 'justification': 'test fixture'}
        return pins
