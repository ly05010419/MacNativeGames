"""Read from the sources: the effects page's shader rows on Tears of the Kingdom's Nintendo Switch 2 Edition (GAME_TOTK2,
2026-12-12). Its shaders are 1.4.3's programs built for its GPU, so every key differs; each is the one whose MSL matches
1.4.3's and that a frame on the field draws in the same place (scratch tk2feat/fx_keys.py, run k1), and each switch was
pictured on / off in the game (run v1):
- grass 585529d8 (left out, the blades go and the short grass stays), volumetric fog 09580d2d and the two fog layers
  c0c7e790 / 02f9ff22 with their own vertex shaders (the scattering images 256x144 / 128x72; the same fragment shaders
  write the 512x288 image in full with other vertex shaders, which stays);
- FXAA 8dd53dae (one texture, nine reads, the early return; the last 3D pass): off, SMAA and sharpening take it over;
- the shadow pre-pass f44b332c / bb440a94 (1.4.3's 9a5e3335 / abbbf48f): the AO patch with a helper of its own (the tap
  distances are literals there, the view position's first term comes from the tap's y) and the shadows switch on .x.
Read, not run: the game run and the offline compile of the patched sources are in the story."""
from pathlib import Path
import re
import unittest

TOTK = Path(__file__).resolve().parents[1] / 'games/totk'
NVN = TOTK / 'third_party/d2r_gfx/gfx/nvn'
FX = (NVN / 'totk_fx.h').read_text()
FIN = (NVN / 'totk_finish.h').read_text()
SSAO = (NVN / 'totk_ssao.h').read_text()
PANEL = (TOTK / 'runtime/settings_game.h').read_text()


def branch(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


def helper(name):
    body = re.search(rf'static const char {name}\[\] =\n(.*?);\n', SSAO, re.S)[1]
    return ''.join(re.findall(r'^\s*"(.*)\\n"', body, re.M))


def entry(key):
    body = re.search(r'\{"%s", (\d+), (\w+),\n(.*?)\},\n' % key, SSAO, re.S)
    return int(body[1]), body[2], re.findall(r'"((?:[^"\\]|\\.)*)"', body[3])


class EffectSwitches(unittest.TestCase):
    def test_the_editions_keys(self):
        table = branch(FX, 'static const fx_effect k_fx[] = {', '\n};\n')
        self.assertIn('{"grass", "草", "Grass", {"585529d8feb23086"}, {0}},', branch(table, '#elif defined(GAME_TOTK2)', '#else'))
        fog = branch(table, '#ifdef GAME_TOTK2', '#else')
        self.assertIn('{"vfog", "体积雾", "Volumetric fog", {"09580d2dc100914e"}, {0}},', fog)
        self.assertIn('{"fog", "雾效", "Fog", {"c0c7e790027dc8ec/852152c41dc0b7e0", "02f9ff22cd06b25e/98d33884371af567"}, {0}},', fog)
        self.assertIn('"3231347c1ef88f06"', branch(table, '#else\n    {"vfog"', '#endif'))   # 1.4.3's unchanged

    def test_available_on_the_edition(self):
        avail = branch(FX, 'int dm_gfx_fx_available(int i) {', '\n}\n')
        self.assertNotIn('GAME_TOTK2', avail)   # the Edition takes 1.4.3's rule: AO and shadows with the AO patch
        self.assertIn('return i >= 0 && i < FX_N && ((i != FX_AO && i != FX_SHADOW) || ssao_on());', branch(avail, '#else', '#endif'))


class Fxaa(unittest.TestCase):
    def test_the_editions_fxaa_key(self):
        site = branch(FIN, '#ifdef GAME_TOTK2\n    if (!strncmp(fs->key, ', '#endif')
        self.assertIn('"8dd53daeb6d472b3"', site)
        self.assertIn('if (!strncmp(fs->key, "22a61cb1ec732aef", 16)) {', site.split('#else')[1])


class AmbientOcclusion(unittest.TestCase):
    def test_both_shadow_prepasses_have_an_entry(self):
        for key, ao, total, sdw in (('f44b332c5b9fd797', '_559', '_2416', ('m_73', '_2666')),
                                    ('bb440a94a646f921', '_593', '_2456', ('m_75', '_2824'))):
            slot, h, (store, call, sstore, scall) = entry(key)
            self.assertEqual((slot, h), (48, 'k_ssao_helper_tk2'))
            stock = re.fullmatch(r'(_\d+) = as_type<int>\((_\d+)\);', store)
            self.assertEqual(stock[1], ao)
            self.assertTrue(call.startswith(f'{ao} = as_type<int>(tk2_ssao_ao({stock[2]}, {total}, (*spvDescriptorSet0.fp_c1)._m0[48], '))
            self.assertEqual(sstore, f'out.{sdw[0]}.x = as_type<float>({sdw[1]});')
            self.assertEqual(scall, f'out.{sdw[0]}.x = (*spvDescriptorSet0.fp_c1)._m0[48].w >= 1.5 ? 1.0 : as_type<float>({sdw[1]});')

    def test_the_helper_keeps_the_stock_value_and_the_switch(self):
        body = helper('k_ssao_helper_tk2').split('static inline float tk2_ssao_ao(')[1]
        switch, stock = body.index('if (fmod(p.w, 2.0) >= 0.5)'), body.index('return stock_ao;')
        self.assertLess(body.index('p = select(p, float4(0.0), isnan(p));'), switch)
        self.assertLess(switch, stock)                                    # the switch before the stock return
        self.assertLess(stock, body.index('const float s ='))             # all-zero parameters: the stock value, bit for bit
        self.assertIn('fp_c1)._m0[48]', SSAO)
        self.assertNotIn('c1[34]', helper('k_ssao_helper_tk2'))            # the Edition's distances are literals

    def test_the_tap_takes_the_first_term_from_y(self):
        tap = helper('k_ssao_helper_tk2').split('static inline float tk2_ssao_tap(')[1].split('}')[0]
        self.assertIn('float vx = fma(-z, fr.y * (t.y + (-0.5)), -pc.x);', tap)
        self.assertIn('float vy = fma(-z, fr.x * (t.x + (-0.5)), -pc.y);', tap)


class Page(unittest.TestCase):
    def test_the_edition_shows_143s_rows(self):
        rows = branch(PANEL, 'static NSArray<TOTKSettingRow *> *settings_effect_rows(void) {', '\n}\n')
        self.assertNotIn('#ifndef TOTK_GAME_V143', rows)                 # no rows of its own that say "not in this version"
        self.assertIn('settings_text("抗锯齿方式","Anti-aliasing method"),@[settings_text("关","Off"),@"FXAA",@"SMAA"]', rows)
        self.assertIn('#ifdef TOTK_GAME_V143   /* HDR: not on the NS2 Edition', rows)   # user 2026-12-11: HDR later
        self.assertIn('#if defined(TOTK_GAME_V143) || defined(GAME_BOTW190) || defined(GAME_TOTK2)\n#define SETTINGS_HAS_AA_ROWS 1', PANEL)
        self.assertIn('|| defined(GAME_TOTK2)\n#define SETTINGS_SSAO 1', PANEL)
        restore = branch(PANEL, 'static void settings_effects_restore(void) {\n char line[512];', '\n}\n')
        self.assertIn('#ifdef SETTINGS_EFFECTS_PATCHED   /* the AA and sharpening rows', restore)


if __name__ == '__main__':
    unittest.main()
