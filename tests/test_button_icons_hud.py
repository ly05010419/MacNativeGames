"""make_button_icons.py: the button guide textures (block-linear addressing, outline rasterizer), without game data."""
import importlib.util
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'games/totk/scripts'))
READY = all(importlib.util.find_spec(m) is not None for m in ('compression.zstd', 'fontTools'))


@unittest.skipUnless(READY, 'needs Python 3.14 and fontTools')
class ButtonGuideTextures(unittest.TestCase):
    def setUp(self):
        import make_button_icons
        self.icons = make_button_icons

    def test_block_linear_covers_the_surface_once(self):
        # 72x72 R8 with 8-GOB blocks, as the game stores Nt_KeyTex*: 2 GOBs wide, 2 blocks high = 16384 bytes
        offsets = {self.icons.gob_offset(x, y, 2, 8) for y in range(72) for x in range(72)}
        self.assertEqual(len(offsets), 72 * 72)
        self.assertTrue(all(0 <= o < 16384 for o in offsets))
        self.assertEqual(self.icons.gob_offset(0, 0, 2, 8), 0)
        self.assertEqual(self.icons.gob_offset(64, 0, 2, 8), 512 * 8)   # the next GOB column starts a block later

    def test_square_with_a_hole(self):
        def draw(pen):   # a square and, reversed, a smaller square inside: nonzero winding leaves it empty
            self.icons.polygon(pen, [(0, 0), (100, 0), (100, 100), (0, 100)])
            self.icons.polygon(pen, [(25, 25), (25, 75), (75, 75), (75, 25)])
        mask = self.icons.rasterize(draw, 72)
        at = lambda x, y: mask[y * 72 + x]
        self.assertEqual(at(6, 6), 255)      # inside the square, past the margin
        self.assertEqual(at(36, 36), 0)      # inside the hole
        self.assertEqual(at(1, 1), 0)        # the margin stays empty
        self.assertEqual(at(6, 65), 255)     # rows run top down: the bottom-left corner is filled too

    def test_hud_textures_of_any_square_size(self):
        # 1.2.1 stores the eight Nt_KeyTex* as 72x72, 1.4.3 as 108x108: a minimal BNTX with each BRTI header the tool reads
        import struct
        for size in (72, 108):
            blob, data_at = bytearray(), {}
            for name in self.icons.HUD_TEXTURES:
                i = len(blob); blob += b'BRTI' + bytes(0x100 - 4)
                struct.pack_into('<H', blob, i + 0x16, 1); struct.pack_into('<I', blob, i + 0x1C, self.icons.R8_UNORM)
                struct.pack_into('<II', blob, i + 0x24, size, size); struct.pack_into('<I', blob, i + 0x34, 3)   # 8-GOB blocks
                n = len(blob); blob += struct.pack('<H', len(name)) + name.encode() + bytes(6); struct.pack_into('<Q', blob, i + 0x60, n)
                p = len(blob); blob += bytes(8); struct.pack_into('<Q', blob, i + 0x70, p); data_at[name] = p
            for name, p in data_at.items():
                struct.pack_into('<Q', blob, p, len(blob)); blob += bytes(((size + 63) // 64) * 512 * 8 * ((size + 63) // 64))
            square = lambda pen: self.icons.polygon(pen, [(0, 0), (100, 0), (100, 100), (0, 100)])
            out = self.icons.redraw_hud(bytes(blob), {cp: (100, square) for cp in self.icons.HUD_TEXTURES.values()})
            centre = struct.unpack_from('<Q', out, next(iter(data_at.values())))[0] + self.icons.gob_offset(size // 2, size // 2, (size + 63) // 64, 8)
            self.assertEqual(out[centre], 255, size)


    def test_every_style_draws_every_hud_texture(self):
        # redraw_hud takes each Nt_KeyTex* from the style's icons; a style without the stick icons (U+E052, U+E05E) stopped
        # the tool with a KeyError before writing the mod (xbox, playstation, playstation-label)
        for name, style in self.icons.STYLES.items():
            missing = set(self.icons.HUD_TEXTURES.values()) - set(style(None))
            self.assertFalse(missing, f'{name}: no icon for {", ".join(f"U+{cp:04X}" for cp in sorted(missing))}')

    def test_playstation_draws_the_face_letters_as_bare_symbols(self):
        # a DualSense UI mod prints the action guide's petals with the icon font, whose shipping copy has no B, X or Y:
        # the playstation styles give the four letters a symbol each, by position or by label like the face icons
        def ink(style, ch):
            advance, draw = style(None)[ord(ch)]
            return self.icons.rasterize(draw, 72)
        by_position, by_label = self.icons.STYLES['playstation'], self.icons.STYLES['playstation-label']
        for ch in 'ABXY':
            self.assertTrue(any(ink(by_position, ch)), ch)
        self.assertEqual(ink(by_position, 'B'), ink(by_label, 'A'))   # Cross: B by position, A by label
        self.assertEqual(ink(by_position, 'A'), ink(by_label, 'B'))   # Circle
        self.assertNotIn(ord('B'), self.icons.STYLES['xbox'](None))   # other styles leave the letters alone

    def test_a_glyph_the_style_keeps_keeps_its_hud_texture(self):
        # the builder's layout style (tools/builder/icons_generate.py) leaves the stick-movement glyphs U+E052, U+E05E as
        # the game draws them; their HUD textures stay the game's too (the Controls page's icons stopped with KeyError 57426)
        import struct
        size, blob, data_at = 72, bytearray(), {}
        for name in self.icons.HUD_TEXTURES:
            i = len(blob); blob += b'BRTI' + bytes(0x100 - 4)
            struct.pack_into('<H', blob, i + 0x16, 1); struct.pack_into('<I', blob, i + 0x1C, self.icons.R8_UNORM)
            struct.pack_into('<II', blob, i + 0x24, size, size); struct.pack_into('<I', blob, i + 0x34, 3)
            n = len(blob); blob += struct.pack('<H', len(name)) + name.encode() + bytes(6); struct.pack_into('<Q', blob, i + 0x60, n)
            p = len(blob); blob += bytes(8); struct.pack_into('<Q', blob, i + 0x70, p); data_at[name] = p
        for name, p in data_at.items():
            struct.pack_into('<Q', blob, p, len(blob)); blob += bytes(((size + 63) // 64) * 512 * 8 * ((size + 63) // 64))
        kept = {0xE052, 0xE05E}
        square = lambda pen: self.icons.polygon(pen, [(0, 0), (100, 0), (100, 100), (0, 100)])
        out = self.icons.redraw_hud(bytes(blob), {cp: (100, square) for cp in self.icons.HUD_TEXTURES.values() if cp not in kept})
        for name, p in data_at.items():
            centre = struct.unpack_from('<Q', out, p)[0] + self.icons.gob_offset(size // 2, size // 2, 1, 8)
            self.assertEqual(out[centre], 0 if self.icons.HUD_TEXTURES[name] in kept else 255, name)

if __name__ == '__main__':
    unittest.main()
