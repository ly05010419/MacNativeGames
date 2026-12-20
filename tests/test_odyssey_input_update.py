"""Super Mario Odyssey is built from update 1.3.0's or 1.4.1's code. Reports 764 and 757-763 (2026-12-18): the base game
alone, or an NSZ update joined as it was (Launcher 1.2.6), passed step 1 and stopped in step 2 on "Expected exactly one
Odyssey update Program NCA". games/odyssey/scripts/inspect_input.py now says in step 1 what is missing."""
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('odyssey_inspect_input', ROOT / 'games/odyssey/scripts/inspect_input.py')
inspect_input = importlib.util.module_from_spec(spec)
spec.loader.exec_module(inspect_input)
BASE = inspect_input.BASE_TITLE


def header(patch=False):
    """An NCA header with one section whose FS header type byte (+4) is 4 (BKTR) for a patch, else 3."""
    h = bytearray(0xC00)
    h[0x400 + 4] = 4 if patch else 3
    return bytes(h)


def nca(name, content_type, title=BASE, patch=False):
    return (dict(name=name, content_type=content_type, title_id=title), header(patch))


class UpdateMissing(unittest.TestCase):
    def test_base_alone_names_the_update(self):
        records = [nca('a.nca', 0), nca('b.nca', 1), nca('c.nca', 2)]
        entries = [(r['name'], 0, 1) for r, _ in records]
        message = inspect_input.update_missing(entries, records)
        self.assertIn('without update 1.3.0 or 1.4.1', message)
        self.assertIn('--update', message)

    def test_compressed_update_is_said(self):
        records = [nca('a.nca', 0), nca('m.nca', 1, title=inspect_input.UPDATE_TITLE)]
        entries = [(r['name'], 0, 1) for r, _ in records] + [('p.ncz', 0, 1)]
        self.assertIn('compressed (NSZ)', inspect_input.update_missing(entries, records))

    def test_base_with_update_passes(self):
        records = [nca('a.nca', 0), nca('p.nca', 0, patch=True), nca('m.nca', 1, title=inspect_input.UPDATE_TITLE)]
        entries = [(r['name'], 0, 1) for r, _ in records]
        self.assertIsNone(inspect_input.update_missing(entries, records))

    def test_step_one_stops_on_it(self):
        source = (ROOT / 'games/odyssey/scripts/inspect_input.py').read_text()
        self.assertIn('message = update_missing(entries, records)', source)
        self.assertIn('run([py, "scripts/inspect_input.py"', (ROOT / 'games/odyssey/scripts/build_odyssey.py').read_text())


if __name__ == '__main__':
    unittest.main()
