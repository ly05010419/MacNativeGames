"""The button icons of the open-source shared fonts (tools/deps/button_icons.py) and the renewal of the sets made without
them. A game looks U+E000-U+E1FF up in the sixth shared font: without the characters the prompts had no icons, and Mario Kart 8
Deluxe, which takes U+E06B for a character it misses, read through a null pointer (the website's reports 434-439)."""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

import build_app  # noqa: E402
from tools.deps import button_icons, cache, open_fonts  # noqa: E402

SLOTS = list(build_app.EXPECTED['shared_fonts_sha256'])


def characters(payload):
    """The code points of a TrueType font's cmap (formats 4 and 12) that map to a glyph other than 0, without fontTools."""
    tables = {}
    for i in range(struct.unpack_from('>H', payload, 4)[0]):
        tag, _, offset, length = struct.unpack_from('>4sIII', payload, 12 + 16 * i)
        tables[tag] = payload[offset:offset + length]
    cmap, found = tables[b'cmap'], set()
    for i in range(struct.unpack_from('>H', cmap, 2)[0]):
        at = struct.unpack_from('>I', cmap, 8 + 8 * i)[0]
        form = struct.unpack_from('>H', cmap, at)[0]
        if form == 12:
            for g in range(struct.unpack_from('>I', cmap, at + 12)[0]):
                first, last, glyph = struct.unpack_from('>III', cmap, at + 16 + 12 * g)
                found |= {code for code in range(first, last + 1) if glyph + code - first}
        elif form == 4:
            n = struct.unpack_from('>H', cmap, at + 6)[0] // 2
            ends = struct.unpack_from(f'>{n}H', cmap, at + 14)
            starts = struct.unpack_from(f'>{n}H', cmap, at + 16 + 2 * n)
            deltas = struct.unpack_from(f'>{n}H', cmap, at + 16 + 4 * n)
            ranges = at + 16 + 6 * n
            for s in range(n):
                offset = struct.unpack_from('>H', cmap, ranges + 2 * s)[0]
                for code in range(starts[s], ends[s] + 1):
                    if code == 0xFFFF:
                        continue
                    glyph = code if not offset else struct.unpack_from('>H', cmap, ranges + 2 * s + offset + 2 * (code - starts[s]))[0]
                    if offset and not glyph:
                        continue
                    if (glyph + deltas[s]) & 0xFFFF:
                        found.add(code)
    return found


def old_set(folder, **changes):
    """A set as FORMAT 1 made it: the same origin, no format."""
    open_fonts.write_slots([(i, name, f'{name}.ttf', b'\0\1\0\0' + b'old%d' % i) for i, name in enumerate(SLOTS)], folder)
    manifest = json.loads((folder / 'manifest.json').read_text())
    del manifest['format']
    (folder / 'manifest.json').write_text(json.dumps({**manifest, **changes}))
    return folder


class Drawings(unittest.TestCase):
    def test_the_buttons_of_a_prompt_have_a_drawing(self):
        wanted = [*range(0xE0A0, 0xE0B7), *range(0xE0C0, 0xE0C6), *range(0xE0D0, 0xE0D7), *range(0xE0E0, 0xE0F3), 0xE0F5,
                  *range(0xE100, 0xE106), *range(0xE110, 0xE117), 0xE06B]
        self.assertEqual([hex(c) for c in wanted if c not in button_icons.DRAWINGS], [])
        self.assertEqual({kind for kind, *_ in button_icons.DRAWINGS.values()} - set(button_icons.DRAW), set())

    def test_the_letters_of_the_face_buttons(self):
        for start, filled in ((0xE0A0, False), (0xE0E0, True)):
            self.assertEqual([button_icons.DRAWINGS[start + i] for i in range(4)], [('round', c, filled) for c in 'ABXY'])

    def test_the_made_font_has_every_character_of_the_range(self):
        made = sorted(cache().glob('open-fonts-*/5-nintendo-extension.bfttf'))
        made = [f for f in made if json.loads((f.parent / 'manifest.json').read_text()).get('format') == open_fonts.FORMAT]
        if not made:
            self.skipTest('the open-source fonts were not made on this Mac (python3 tools/deps fonts)')
        for font in made:
            found = characters(font.read_bytes()[8:])
            missing = set(range(button_icons.FIRST, button_icons.LAST + 1)) - found
            self.assertEqual(sorted(map(hex, missing)), [])
            self.assertGreater(len(found), 2000)     # Noto Sans Symbols 2's own are still there


class StandardFont(unittest.TestCase):
    def test_only_the_text_ellipsis_sits_on_the_baseline(self):
        from io import BytesIO
        try:
            from fontTools.ttLib import TTFont
        except ImportError:
            self.skipTest('fontTools is installed in the font builder environment')
        made = [f for f in cache().glob('open-fonts-*/0-standard.bfttf')
                if json.loads((f.parent / 'manifest.json').read_text()).get('format') == open_fonts.FORMAT]
        if not made:
            self.skipTest('the open-source fonts were not made on this Mac')
        for path in made:
            font = TTFont(BytesIO(path.read_bytes()[8:]))
            for table in font['cmap'].tables:
                if not table.isUnicode():
                    continue
                text, math = table.cmap[0x2026], table.cmap[0x22EF]
                self.assertEqual(font['glyf'][text].yMin, 0)
                self.assertGreater(font['glyf'][math].yMin, font['glyf'][text].yMax)
                self.assertEqual(font['hmtx'][text], font['hmtx'][math])


class WorkMemory(unittest.TestCase):
    def test_a_font_engine_with_little_memory_can_hold_every_font(self):
        """Mario Kart 8 Deluxe ended at its first character: its engine's 160 KB held none of the fonts (compact())."""
        made = [f for f in (Path.home() / 'Library/Caches/MacNativeGames/deps').glob('open-fonts-*/*.bfttf')
                if json.loads((f.parent / 'manifest.json').read_text()).get('format') == open_fonts.FORMAT]
        if not made:
            self.skipTest('the open-source fonts were not made on this Mac')
        for path in made:
            font = path.read_bytes()[8:]
            tables = {font[o:o + 4]: struct.unpack_from('>II', font, o + 8)
                      for o in range(12, 12 + 16 * struct.unpack_from('>H', font, 4)[0], 16)}
            start, _ = tables[b'cmap']
            for at in range(start + 4, start + 4 + 8 * struct.unpack_from('>H', font, start + 2)[0], 8):
                platform, _, offset = struct.unpack_from('>HHI', font, at)
                self.assertEqual((platform, offset % 2), (open_fonts.WINDOWS, 0), path.name)
            self.assertFalse({b'fpgm', b'prep', b'cvt '} & set(tables), path.name)

    def test_every_slot_goes_through_compact(self):
        source = (ROOT / 'tools/deps/open_fonts.py').read_text()
        convert = source[source.index('def convert('):source.index('def _url(')]
        self.assertLess(convert.index('with_icons('), convert.index('compact('))
        self.assertLess(convert.index('compact('), convert.index('write_slots('))


class Renewal(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name) / 'work'
        self.made = Path(tmp.name) / 'made'
        open_fonts.write_slots([(i, name, f'{name}.ttf', b'\0\1\0\0' + b'new%d!' % i) for i, name in enumerate(SLOTS)], self.made)

    def renew(self):
        return open_fonts.renew(self.work, lambda: self.made)

    def test_a_set_without_icons_is_replaced_wherever_a_build_keeps_it(self):
        for rel in ('fonts', 'extracted/firmware/shared-fonts', 'totk/extracted/firmware/shared-fonts'):
            folder = old_set(self.work / rel)
            self.assertEqual(self.renew(), [folder], rel)
            self.assertEqual((folder / '5-nintendo-extension.bfttf').read_bytes(), (self.made / '5-nintendo-extension.bfttf').read_bytes())
            build_app.validate_fonts(folder)
            self.assertEqual(self.renew(), [], 'a second time changes nothing')

    def test_firmware_fonts_are_never_replaced(self):
        folder = old_set(self.work / 'extracted/firmware/shared-fonts', origin='firmware')
        before = (folder / 'manifest.json').read_bytes()
        self.assertEqual(self.renew(), [])
        self.assertEqual((folder / 'manifest.json').read_bytes(), before)
        manifest = json.loads(before)
        del manifest['origin']                   # what extract_shared_fonts.py writes
        (folder / 'manifest.json').write_text(json.dumps(manifest))
        self.assertEqual(self.renew(), [])

    def test_the_table_the_runtime_checks_the_fonts_against_follows(self):
        """As games/totk/scripts/prepare_shared_fonts.py writes it: a table of the old fonts ends the game."""
        import subprocess
        tree = self.work / 'totk'
        old_set(tree / 'extracted/firmware/shared-fonts')
        (tree / 'scripts').mkdir()
        script = tree / 'scripts/prepare_shared_fonts.py'
        script.write_bytes((ROOT / 'games/totk/scripts/prepare_shared_fonts.py').read_bytes())
        write = lambda: subprocess.run([sys.executable, '-I', script, '--version', 'v143'], check=True, capture_output=True)
        write()
        table = tree / 'build/game-data/v143/shared-fonts.txt'
        old = table.read_text()
        self.renew()
        renewed = table.read_text()
        self.assertNotEqual(renewed, old)
        write()
        self.assertEqual(renewed, table.read_text())


class Callers(unittest.TestCase):
    def test_every_update_renews_the_fonts_before_it_uses_them(self):
        text = (ROOT / 'update_runtime.py').read_text()
        main = text[text.index('\ndef main(argv)'):]
        self.assertLess(main.index('renew_open_fonts(work)'), main.index('module.update(app, work)'))
        port = main[main.index('if port_game:'):]
        self.assertLess(port.index('renew_open_fonts(work)'), port.index('remake=args.seed, shared=listfile'))
        self.assertLess(main.index('renew_open_fonts(new_res)'), main.index('build_app.sign_app(tmp'))

    def test_a_full_build_of_the_launcher_renews_them_too(self):
        text = (ROOT / 'tools/builder_jobs/build_job.py').read_text()
        self.assertLess(text.index('        renew_open_fonts(work)\n'), text.index('proc = subprocess.Popen([python'))


if __name__ == '__main__':
    unittest.main()
