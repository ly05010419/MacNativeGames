"""A Nintendo Switch 2 game built from a .nup takes its icon out of the player's own file: the package table's meta block
carries TLV ICON, the same JPEG a card image's control NCA holds for a Switch 1 game, so the Switch 2 app no longer has to
draw the "game name on two colours" icon (games/*/assets/app-icon-original.json). A dump folder has no control data and
keeps the drawn one. Nothing is downloaded and no picture is tracked (tests/test_no_game_art.py)."""
import ast
import importlib.util
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
NUP_LIB = REPO / 'games/oot/third_party/nup'
SCRIPT = REPO / 'games/totk/scripts/extract_app_icon.py'
APP = REPO / 'build_app.py'
TOTK2_PROGRAM = 0x0400F2C0115B6001   # the one program package of Tears of the Kingdom's Switch 2 Edition .nup

sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / 'tests'))
sys.path.insert(0, str(NUP_LIB))

from nup import format as fmt  # noqa: E402
from nup_game import make_game_nup  # noqa: E402


def load_icon_script():
    sys.path.insert(0, str(SCRIPT.parent))   # extract_app_icon imports extract_exefs and extract_romfs next to it
    spec = importlib.util.spec_from_file_location('extract_app_icon_nup', SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def png(width=4, height=4):
    """A valid little PNG (four red pixels), so sips and iconutil really run; no game's picture."""
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data) & 0xFFFFFFFF)
    ihdr = struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)
    raw = b''.join(b'\x00' + bytes([255, 0, 0]) * width for _ in range(height))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b'')


def meta_block(readings):
    """A meta block of (TLV type, payload) records, as a package's meta block holds them."""
    return b''.join(fmt._tlv_s.pack(t, 0, len(payload)) + payload for t, payload in readings)


def icon_calls():
    """(line, the arguments the call names) of every extract_app_icon.py call in build_app.py, and whether a try with
    handlers wraps it (the icon must never stop the build, #2401)."""
    tree = ast.parse(APP.read_text())
    parents = {child: node for node in ast.walk(tree) for child in ast.iter_child_nodes(node)}
    found = []
    for node in ast.walk(tree):
        if not isinstance(node, ast.Call):
            continue
        names = [n.value for n in ast.walk(node) if isinstance(n, ast.Constant) and isinstance(n.value, str)]
        if 'scripts/extract_app_icon.py' not in names:
            continue
        guarded, up = False, node
        while up in parents:
            up = parents[up]
            if isinstance(up, ast.Try) and up.handlers:
                guarded = True
                break
        found.append((node.lineno, names, guarded))
    return found


class NupIcon(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)

    def nup(self, metas=None):
        return make_game_nup(self.dir / 'probe.nup',
                             (TOTK2_PROGRAM, fmt.KIND_BASE, 0, {'main': b'code'}, {'a.bin': b'a'}),
                             metas=metas)

    def test_the_icon_is_read_from_the_package_tables_meta_block(self):
        picture = png()
        got = load_icon_script().nup_icon(self.nup({TOTK2_PROGRAM: meta_block([(3, picture)])}), NUP_LIB)
        self.assertEqual(got, picture)

    def test_the_readers_own_tlv_numbering_is_read_too(self):
        # Nintendo's tools number the block NPDM 1, NACP 2, ICON 3, one above the reader's enum (TLV_ICON 2): both are read
        picture = png()
        got = load_icon_script().nup_icon(self.nup({TOTK2_PROGRAM: meta_block([(fmt.TLV_ICON, picture)])}), NUP_LIB)
        self.assertEqual(got, picture)

    def test_a_payload_that_is_no_picture_is_not_an_icon(self):
        # the block's other records come too (NPDM starts "META"): only a JPEG or PNG header is the icon
        meta = meta_block([(3, b'META' + bytes(64)), (4, b'1.4.3')])
        self.assertIsNone(load_icon_script().nup_icon(self.nup({TOTK2_PROGRAM: meta}), NUP_LIB))

    def test_a_package_without_a_meta_block_has_no_icon(self):
        self.assertIsNone(load_icon_script().nup_icon(self.nup(), NUP_LIB))

    def test_the_script_writes_the_icns_from_the_nup(self):
        out = self.dir / 'AppIcon.icns'
        nup = self.nup({TOTK2_PROGRAM: meta_block([(3, png())])})
        r = subprocess.run([sys.executable, '-B', str(SCRIPT), str(nup), '--nup-lib', str(NUP_LIB), '--output', str(out)],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertGreater(out.stat().st_size, 1000)
        self.assertIn(str(out), r.stdout)

    def test_a_nup_without_the_reader_is_refused(self):
        nup = self.nup({TOTK2_PROGRAM: meta_block([(3, png())])})
        r = subprocess.run([sys.executable, '-B', str(SCRIPT), str(nup), '--output', str(self.dir / 'x.icns')],
                           capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('needs --nup-lib', r.stderr)

    def test_the_build_reads_the_nup_first_and_draws_only_without_one(self):
        calls = icon_calls()
        nup = [(line, names, guarded) for line, names, guarded in calls if '--nup-lib' in names]
        drawn = [(line, names, guarded) for line, names, guarded in calls if '--original' in names]
        self.assertEqual(len(nup), 1, 'main_ns2 extracts a .nup\'s icon once')
        self.assertTrue(nup[0][2], 'the .nup icon must not stop the build (#2401)')
        self.assertEqual(len(drawn), 1, 'the drawn icon stays for a dump folder')
        self.assertIn('--original', drawn[0][1], 'a dump folder keeps the drawn icon')
        self.assertTrue(drawn[0][2], 'the drawn icon must not stop the build (#2401)')
        for line, names, _ in calls:   # the script imports extract_exefs, which needs cryptography
            self.assertIn('.venv/bin/python', names, f'build_app.py:{line} runs the icon script without the build packages')
        text = APP.read_text()
        self.assertIn("if not from_nup and (not icon.is_file() or not receipt.is_file()):", text,
                      'the drawn icon replaces no .nup one, and a dump after a .nup build draws again')


if __name__ == '__main__':
    unittest.main()
