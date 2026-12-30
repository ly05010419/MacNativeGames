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
import shutil
import subprocess
import tempfile
import unittest

TOTK = Path(__file__).resolve().parents[1] / 'games/totk'
NVN = TOTK / 'third_party/d2r_gfx/gfx/nvn'
FX = (NVN / 'totk_fx.h').read_text()
FIN = (NVN / 'totk_finish.h').read_text()
MTL = (NVN / 'nvn_mtl.m').read_text()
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


class ComposeAndUpscale(unittest.TestCase):
    @staticmethod
    def _compiler():
        if shutil.which('xcrun'):
            return ['xcrun', 'clang']
        c = shutil.which('clang') or shutil.which('cc')
        return [c] if c else None

    def test_compose_and_diag_macros_by_target(self):
        compiler = self._compiler()
        if not compiler:
            self.skipTest('no C compiler available')
        tk2_sdr = '6b1084b28602c5776ef1485251edf6a2cb695cfb6050fcf02bf4f30b5d0bc6fb-0001'
        tk2_hdr = '69a7a9f20650d9c34b716e26d79fb94da8109ed7a5b29fb83857c6fb213c3390-0001'
        s1_totk = '0ac9a54938974396000000000000000000000000000000000000000000000000-0001'
        botw190 = 'f7ee6fe10b925543e905dfc9437ce67dc21a118d465b03bb3c9eccafdf2e33c4-0001'
        botw160 = 'd14b1c38f70d2ed8355a18183099d088e798b831f919c8be4d1f797a3cdc2689-0001'
        botw2_sdr = '8df2e4b9effddb1f1a874a09914c37bac8e348df06315925efb3cecc1bddd15c-0001'
        botw2_hdr = 'e10312019a4e8c0ea507142e5e0bc42ae8cd3131c180d5cf769a6e890b4ca9c0-0001'
        splr = '497030cc168cca360ac7728b0fb1ca59ae18a4970dce2046b4065fbbac141c01-0001'
        oot = '99d1ecbf2947464b000000000000000000000000000000000000000000000000-0001'
        negatives = [
            '6b1084b28602c5776ef1485251edf6a2cb695cfb6050fcf02bf4f30b5d0bc6fb',       # missing '-'
            '69a7a9f20650d9c34b716e26d79fb94da8109ed7a5b29fb83857c6fb213c3391-0001',  # 1-bit flip
            '8dd53daeb6d472b328a0fc0ebc3aaf21b9655bbf5063b3808ad7d14be22b4d81-0001',  # TK2 FXAA
            '1afa0655ea0aabad54dd4b384e34204f61444a1e591c6a23d48a592a4f63ffd0-0001',  # TK2 EASU
            'd6317aa49af52d75000000000000000000000000000000000000000000000000-0001',  # TK2 UI blit
            '28e0e425f369e5e6000000000000000000000000000000000000000000000000-0001',  # TK2 PQ copy
        ]
        all_keys = [tk2_sdr, tk2_hdr, s1_totk, botw190, botw160, botw2_sdr, botw2_hdr, splr, oot, *negatives]
        probe_c = (
            '#include <stdio.h>\n'
            '#include "nvn_obj.h"\n'
            'typedef struct { const char *key; } FakeFs;\n'
            'int main(void) {\n'
            '    const char *keys[] = {\n' +
            ''.join(f'        "{k}",\n' for k in all_keys) +
            '    };\n'
            '    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {\n'
            '        FakeFs s = { keys[i] }, *fs = &s;\n'
            '        printf("%s %d %d\\n", keys[i], TAA_COMPOSE(fs) ? 1 : 0, TOTK_DIAG_COMPOSE(fs) ? 1 : 0);\n'
            '    }\n'
            '    return 0;\n'
            '}\n'
        )
        targets = (
            ('tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], {tk2_sdr, tk2_hdr}, {tk2_sdr, tk2_hdr}),
            ('totk143', ['-DTOTK_GAME_V143=1'], {s1_totk}, {s1_totk}),
            ('botw190', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1'], {botw190}, set()),
            ('botw160', ['-DGAME_BOTW=1', '-DGAME_BOTW160=1'], {botw160}, set()),
            ('splr', ['-DGAME_SPLR=1'], {splr}, set()),
            ('oot', ['-DGAME_OOT=1'], {oot}, set()),
            ('botw2', ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], {botw2_sdr, botw2_hdr}, set()),
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'compose_probe.c'
            exe = Path(tmp) / 'compose_probe'
            src.write_text(probe_c)
            for label, defines, expect_taa, expect_diag in targets:
                res = subprocess.run(
                    [*compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                     *defines, f'-I{NVN}', f'-I{NVN / "include"}', str(src), '-o', str(exe)],
                    capture_output=True, text=True,
                )
                self.assertEqual(res.returncode, 0, f'{label}: compile failed:\n{res.stderr}')
                lines = subprocess.check_output([str(exe)], text=True).strip().splitlines()
                got_taa = {k for line in lines for k, t, _ in [line.split()] if t == '1'}
                got_diag = {k for line in lines for k, _, d in [line.split()] if d == '1'}
                self.assertEqual(got_taa, expect_taa, f'{label}: TAA_COMPOSE mismatch')
                self.assertEqual(got_diag, expect_diag, f'{label}: TOTK_DIAG_COMPOSE mismatch')

    def test_easu_keys_by_target(self):
        compiler = self._compiler()
        if not compiler:
            self.skipTest('no C compiler available')
        fn = branch(MTL, 'static int easu_site(', '\nstatic int mfxup_dock(')
        site = branch(fn, '#ifdef GAME_TOTK2', '#endif') + '#endif\n'
        tk2_hdr = '1afa0655ea0aabad54dd4b384e34204f61444a1e591c6a23d48a592a4f63ffd0-0001'
        tk2_sdr = '4bc7679d1d1ac2302e5c009885495cf5154a775a2e3065712503d7db3ac0e12b-0001'
        s1_hdr = 'ac58fc18eda5f3878b16074dc28cd441644a66710f1b73954d39e57ac357561b-0001'
        s1_sdr = 'a3a570eb159202f14bc86479b0d3a012ecd830b8550505536eb70bf82372e4bb-0001'
        botw190_dock = 'bd7ffdd435c6c3bc997653d5fb9a0cc7f2f411dd51ce88c3cafe6574c8624908-0001'
        negatives = [
            '1afa0655ea0aabad54dd4b384e34204f61444a1e591c6a23d48a592a4f63ffd0',       # missing '-'
            '2a5318b2e6a1aee2000000000000000000000000000000000000000000000000-0001',  # TK2 FSR+PQ
            '6b1084b28602c5776ef1485251edf6a2cb695cfb6050fcf02bf4f30b5d0bc6fb-0001',  # TK2 compose
        ]
        all_keys = [tk2_hdr, tk2_sdr, s1_hdr, s1_sdr, botw190_dock, *negatives]
        probe_c = (
            '#include <stdio.h>\n'
            '#include "nvn_obj.h"\n'
            'static int g_botw_called;\n'
            'void botw_mfx_scene_ready(void);\n'
            'void botw_mfx_scene_ready(void) { g_botw_called = 1; }\n'
            'typedef struct { const char *key; } FakeFs;\n'
            'static int match_easu(const FakeFs *fs) {\n'
            '    g_botw_called = 0;\n'
            f'{site}'
            '    return hdr;\n'
            '}\n'
            'int main(void) {\n'
            '    (void)botw_mfx_scene_ready;\n'
            '    const char *keys[] = {\n' +
            ''.join(f'        "{k}",\n' for k in all_keys) +
            '    };\n'
            '    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {\n'
            '        FakeFs s = { keys[i] };\n'
            '        int r = match_easu(&s);\n'
            '        printf("%s %d %d\\n", keys[i], r, g_botw_called);\n'
            '    }\n'
            '    return 0;\n'
            '}\n'
        )
        targets = (
            ('tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1'], {tk2_hdr: 1, tk2_sdr: 0}),
            ('totk143', ['-DTOTK_GAME_V143=1'], {s1_hdr: 1, s1_sdr: 0}),
            ('botw190', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1'], {s1_hdr: 1, s1_sdr: 0, botw190_dock: 0}),
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / 'easu_probe.c'
            exe = Path(tmp) / 'easu_probe'
            src.write_text(probe_c)
            for label, defines, expected in targets:
                res = subprocess.run(
                    [*compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                     *defines, f'-I{NVN}', f'-I{NVN / "include"}', str(src), '-o', str(exe)],
                    capture_output=True, text=True,
                )
                self.assertEqual(res.returncode, 0, f'{label}: compile failed:\n{res.stderr}')
                lines = subprocess.check_output([str(exe)], text=True).strip().splitlines()
                got = {k: int(r) for line in lines for k, r, _ in [line.split()] if int(r) >= 0}
                self.assertEqual(got, expected, f'{label}: easu_site mismatch')

    def test_easu_copy_is_off_by_default_and_only_at_the_canvas_size(self):
        """TOTK_EASU_COPY (2026-12-29): the game's upscale only sharpens at native 4K; the copy is softer, so it is a choice."""
        fn = branch(MTL, 'static int easu_copy_draw(', '\n}\n')
        self.assertIn('getenv("TOTK_EASU_COPY"); on = e && !strcmp(e, "1");', fn)
        self.assertIn('if (!on || g_hdr_draw_native || strncmp(fs->key, "1afa0655ea0aabad", 16)) return 0;', fn)
        self.assertIn('!= 3 || !src || !dst ||', fn)
        self.assertLess(fn.index('fin_ps('), fn.index('rp_end();'))   # a pipeline that cannot be made keeps the game's draw
        self.assertIn('if (!strcmp(name, "easu_copy")) { atomic_store(&g_easu_copy, v != 0);', MTL)
        before = MTL[:MTL.index('static int easu_copy_draw(')]
        self.assertEqual(before[before.rindex('\n#'):].split('\n')[1], '#ifdef GAME_TOTK2')
        site = branch(MTL, 'static int easu_site(', '\nstatic int mfxup_dock(')
        same = site.index('if (!why && cw == dst.width && ch == dst.height) { *src_out = src; *dst_out = dst; }')
        self.assertLess(same, site.index('if (!why && (cw >= dst.width || ch >= dst.height)) why = 3;'))   # MetalFX still refuses it
        draw = MTL[MTL.index('static int mfxup_draw(NvProg *pr) {'):]
        self.assertLess(draw.index('if (fin_draw(fs)) return 1;'), draw.index('if (easu_copy_draw(fs)) return 1;'))   # FXAA / SMAA write its source first
        self.assertIn('if (SHARP < 0.0) return float4(clamp(c.rgb, 0.0, 3.5), 1.0);', FIN)   # as 1afa0655 ends

    def test_diag_sites_are_totk_only_and_locked(self):
        self.assertEqual(len(re.findall(r'TOTK_DIAG_COMPOSE\(', MTL)), 3)
        self.assertNotIn('"0ac9a54938974396"', MTL)
        self.assertIn('pthread_mutex_lock(&g_flash_hdr_mu); g_flash_tonemap_target = t;', MTL)
        self.assertIn('pthread_mutex_lock(&g_flash_hdr_mu); g_flash_hdr_source = t;', MTL)
        self.assertIn('pthread_mutex_lock(&g_flash_hdr_mu); hs = g_flash_hdr_source; ts = g_flash_tonemap_target;', MTL)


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
        self.assertIn('#if defined(TOTK_GAME_V143) || defined(GAME_TOTK2)\n if(totk_hdr_available())settings_hdr_rows(rows);', rows)
        self.assertNotIn('GAME_BOTW2', rows)
        self.assertIn('|| defined(GAME_TOTK2)\n#define SETTINGS_HAS_AA_ROWS 1', PANEL)
        self.assertIn('|| defined(GAME_TOTK2)\n#define SETTINGS_SSAO 1', PANEL)
        restore = branch(PANEL, 'static void settings_effects_restore(void) {\n char line[512];', '\n}\n')
        self.assertIn('#ifdef SETTINGS_EFFECTS_PATCHED   /* the AA and sharpening rows', restore)


if __name__ == '__main__':
    unittest.main()
