"""Read from the sources: the live button prompts on Tears of the Kingdom's Nintendo Switch 2 Edition (GAME_TOTK2,
2026-12-12), 1.4.3's font cache hook at the Edition's addresses.
The Edition's flush main+0xcd9e80 is 1.4.3's main+0xcd8810 with a pacibsp in front (the same prologue and constants, every
cache and glyph offset read as often); its two calls are main+0xce8ee0 / main+0xcd9e64, its pool map the veneer
main+0x11024a4 it calls itself (scratch tk2feat: the disassembly of both mains). Its HUD masks are 1.4.3's eight, byte
for byte, so the packaging step that writes them takes the Edition too."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'games/totk/runtime'
GENERIC = (RUNTIME / 'prompt_cache.h').read_text()
V143 = (RUNTIME / 'prompt_cache_v143.h').read_text()
TK2 = (RUNTIME / 'tk2_patches.h').read_text()


def bl(at, to):
    return 0x94000000 | ((to - at) // 4 & 0x03ffffff)


class Hook(unittest.TestCase):
    def sites(self, text, name):
        body = re.search(r'static const PromptCacheSites %s = \{(.*?)\};' % name, text, re.S)[1]
        calls = [int(x, 16) for x in re.search(r'\.calls = \{(0x[0-9a-f]+), (0x[0-9a-f]+)\}', body).groups()]
        return calls, int(re.search(r'\.original = (0x[0-9a-f]+)', body)[1], 16), int(re.search(r'\.map = (0x[0-9a-f]+)', body)[1], 16)

    def test_the_editions_addresses(self):
        self.assertEqual(self.sites(TK2, 'TK2_PROMPT_SITES'), ([0xce8ee0, 0xcd9e64], 0xcd9e80, 0x11024a4))
        self.assertEqual(self.sites(V143, 'V143_PROMPT_SITES'), ([0xc624e8, 0xcd87fc], 0xcd8810, 0x10b6344))   # unchanged
        # the words the Edition's rewritten main holds at both calls (main.patched.bin, 2026-12-12)
        self.assertEqual((bl(0xcd9e64, 0xcd9e80), bl(0xce8ee0, 0xcd9e80)), (0x94000007, 0x97ffc3e8))

    def test_one_hook_for_both(self):
        self.assertIn('#include "prompt_cache.h"', V143)
        self.assertIn('#include "prompt_cache.h"', TK2)
        self.assertNotIn('0xcd8810', re.sub(r'/\*.*?\*/', '', GENERIC, flags=re.S))   # the addresses live with each version
        self.assertIn('if (prompt_cache_u32(m->base, s->calls[i]) != expected) {', GENERIC)   # checked before any word is written
        self.assertLess(GENERIC.index('!= expected'), GENERIC.index('memcpy(m->base + s->calls[i], &branch'))

    def test_the_editions_veneer(self):
        self.assertIn('prompt_cache_hook(m, &TK2_PROMPT_SITES, block + TK2_PROMPT, block + TK2_VENEERS);', TK2)
        self.assertIn('effects_install(m, &TK2_EFFECTS_SITES, block + TK2_EFFECTS, block + TK2_PROMPT,', TK2)
        self.assertIn('TK2_EFFECTS + EFFECTS_STUB_BYTES <= TK2_PROMPT', TK2)
        self.assertIn('TK2_PROMPT + 16 <= TK2_VENEERS', TK2)


class PageAndPackaging(unittest.TestCase):
    def test_the_row_shows_on_the_edition(self):
        panel = (RUNTIME / 'settings_game.h').read_text()
        row = panel.index('settings_text("按键提示图标","Button prompts")')
        self.assertTrue(panel[:row].rstrip().splitlines()[-2].startswith('#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)'))

    def test_the_hud_masks_are_written_for_the_edition(self):
        build = (ROOT / 'build_app.py').read_text()
        self.assertIn("    if version in ('v143', 'tk2'):", build[build.index('def prepare_prompt_assets('):])
        script = (ROOT / 'games/totk/scripts/prepare_prompt_hud.py').read_text()
        self.assertIn("choices=('v143', 'tk2')", script)


if __name__ == '__main__':
    unittest.main()
