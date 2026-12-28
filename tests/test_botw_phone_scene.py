"""Breath of the Wild's scene size on iPhone / iPad (game_patches_botw.c): both display-mode pairs come from the data page
after main, so the pane's custom scene (TOTK_RENDER_RES, user 2026-11-17) takes effect without new code on the device,
which cannot write code. The patched load must read the slot the start writes, and no other patch may own that slot."""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'games/totk/runtime/game_patches_botw.c'


def ldr_x_offset(word):
    """LDR Xt, [Xn, #imm] (unsigned offset): (rt, rn, byte offset), or None for another instruction."""
    if word & 0xffc00000 != 0xf9400000:
        return None
    return word & 31, (word >> 5) & 31, ((word >> 10) & 0xfff) * 8


def body(text, name):
    return re.search(r'static void ' + name + r'\(Module \*m\) \{.*?\n}', text, re.S).group(0)


class PhoneScene(unittest.TestCase):
    def setUp(self):
        self.text = SOURCE.read_text()

    def check_pair(self, name, screen):
        fn = body(self.text, name)
        load = re.search(r'put_word\(m, \w+(?: \+ 4)?, (0x[0-9a-f]+)u, "(?:docked|handheld) render size"\);\s*/\* ldr', fn)
        self.assertIsNotNone(load, f'{name}: the pair load')
        rt, rn, offset = ldr_x_offset(int(load.group(1), 16))
        self.assertEqual((rt, rn), (8, 8), f'{name}: x8 holds the pair the game stores next (str x8)')
        store = re.search(r'atomic_store\(\(_Atomic uint64_t \*\)\(void \*\)\(page \+ (\w+)\), output_floats\((\d+), render\)\)', fn)
        self.assertIsNotNone(store, f'{name}: the start writes the pair')
        self.assertEqual(int(store.group(1), 0), offset, f'{name}: the load reads the slot the start writes')
        self.assertEqual(int(store.group(2)), screen, f'{name}: the screen width of that mode\'s canvas')
        # the custom scene reaches this mode, held at this mode's canvas (the pair's screen width)
        self.assertIn(f'phone_scene_custom({screen})', fn, f'{name}: the custom scene, held at the {screen}-wide canvas')
        # and it is what the pair carries when given; otherwise the presets' scene
        self.assertIn('render = custom ? custom :', fn, f'{name}: the custom width decides the render width')
        return offset

    def test_both_modes_read_their_own_slot(self):
        docked = self.check_pair('patch_render_phone', 1920)
        handheld = self.check_pair('patch_phone_render', 1280)
        # The other slots of the page: real-time frame step +0, pad tick +8, ultrawide +0x20 (both modes run on the phone),
        # the Mac's output size pair at +24 (g_out_page[1], not written as a (page + N) literal), and the Mac 1.9.0 Havok
        # deactivation tick table at +0x80.
        self.assertIn('g_out_page = (_Atomic uint64_t *)(void *)(page + 16);', self.text)
        taken = {0, 8, 0x20, 24, 0x80}
        for slot in (docked, handheld):
            self.assertNotIn(slot, taken)
        self.assertNotEqual(docked, handheld)
        for found in re.findall(r'\(page \+ (\w+)\)', self.text):
            self.assertIn(int(found, 0), taken | {docked, handheld}, f'a page slot nobody listed: +{found}')
        self.assertIn('const unsigned custom = phone_scene_custom(1280), render = custom ? custom : 960;', self.text,
                      'handheld without a custom scene keeps 960x540')
        # the patch comment no longer describes the 960.0 movk as what the phone runs
        self.assertNotIn('-> movk x8, #0x4470, lsl #48 (960.0)', self.text)

    def test_custom_sizes_stay_within_each_modes_canvas(self):
        # Above the canvas the game cannot make its heaps: docked's canvas is 1920x1080, handheld's 1280x720. The list
        # goes up to the docked canvas for faster devices (user 2026-11-17); a size above a mode's canvas is held there.
        fn = body_fn(self.text, 'phone_scene_custom')
        sizes = re.search(r'sizes\[\] = \{(.*?)\};', fn, re.S).group(1)
        pairs = re.findall(r'\{"(\d+)x(\d+)", (\d+)\}', sizes)
        self.assertEqual([p[0] for p in pairs], ['1920', '1600', '1280', '960', '800', '640'])
        for w, h, width in pairs:
            self.assertEqual(w, width)
            self.assertEqual(int(w) * 9 // 16, int(h), '16:9, as the render height follows the width')
        self.assertIn('if (sizes[i].width <= canvas_w) return sizes[i].width;', fn)
        self.assertIn('return canvas_w;', fn, 'a size above the canvas is held at the canvas, never above it')


class ComposeUpscale(unittest.TestCase):
    """MetalFX's scene upscale on the phone: Breath of the Wild's handheld compose (tone mapping) samples the small scene
    and writes the 1280x720 canvas itself, with no upscale draw of its own, so mfxup_draw must recognise every game's
    compose shader (TAA_COMPOSE), not only Tears of the Kingdom's 0ac9a549. Without it the pane's MetalFX row does
    nothing in handheld play (iPad 2026-11-17: on, and no replacement in a 3 minute run)."""
    def test_compose_path_takes_each_games_compose(self):
        nvn = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
        text = (nvn / 'nvn_mtl.m').read_text()
        draw = re.search(r'static int mfxup_draw\(NvProg \*pr\) \{.*?\n}', text, re.S).group(0)
        guard = re.search(r'\n    if \((.*?)\) return 0;[^\n]*\n    int tid = \(int\)\(S\.tex\[1\]\[0\]', draw).group(1)
        self.assertTrue(guard.startswith('!MFXUP_COMPOSE(fs)'), guard)
        # BotW on iOS and TotK (Switch 1 + NS2) take the compose. BotW (1.9.0 and NS2) on Mac, Splatoon Raiders
        # and Ocarina of Time (it upscales later, oot_net_bypass.inc) do not.
        macro = re.search(r'#if \(\(defined\(GAME_BOTW\) \|\| defined\(GAME_BOTW2\)\) && !TARGET_OS_IPHONE\) \|\| defined\(GAME_SPLR\) \|\| defined\(GAME_OOT\)[^\n]*\n'
                          r'#define MFXUP_COMPOSE\(fs\) (.*)\n#else\n#define MFXUP_COMPOSE\(fs\) (.*)\n#endif', text)
        self.assertIsNotNone(macro)
        self.assertEqual(macro.groups(), ('0', 'TAA_COMPOSE(fs)'))
        compiler = ['xcrun', 'clang'] if shutil.which('xcrun') else ([c] if (c := shutil.which('clang') or shutil.which('cc')) else None)
        if not compiler:
            self.skipTest('no C compiler available')
        # Compile and run real preprocessor/C evaluation of TAA_COMPOSE and MFXUP_COMPOSE from nvn_obj.h + nvn_mtl.m.
        cases = (
            # (label, defines, expected_taa_matches, expect_mfxup_compose)
            ('botw190_mac', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=0'],
             {'f7ee6fe10b925543e905dfc9437ce67dc21a118d465b03bb3c9eccafdf2e33c4-0'}, False),
            ('botw190_ios', ['-DGAME_BOTW=1', '-DGAME_BOTW190=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=1'],
             {'f7ee6fe10b925543e905dfc9437ce67dc21a118d465b03bb3c9eccafdf2e33c4-0'}, True),
            ('botw160_ios', ['-DGAME_BOTW=1', '-DGAME_BOTW160=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=1'],
             {'d14b1c38f70d2ed8355a18183099d088e798b831f919c8be4d1f797a3cdc2689-0'}, True),
            ('botw2_mac', ['-DGAME_BOTW2=1', '-DGAME_NS2=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=0'],
             {'8df2e4b9effddb1f1a874a09914c37bac8e348df06315925efb3cecc1bddd15c-0',
              'e10312019a4e8c0ea507142e5e0bc42ae8cd3131c180d5cf769a6e890b4ca9c0-0'}, False),
            ('botw2_ios', ['-DGAME_BOTW2=1', '-DGAME_NS2=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=1'],
             {'8df2e4b9effddb1f1a874a09914c37bac8e348df06315925efb3cecc1bddd15c-0',
              'e10312019a4e8c0ea507142e5e0bc42ae8cd3131c180d5cf769a6e890b4ca9c0-0'}, True),
            ('splr', ['-DGAME_SPLR=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=0'],
             {'497030cc168cca360ac7728b0fb1ca59ae18a4970dce2046b4065fbbac141c01-0'}, False),
            ('oot', ['-DGAME_OOT=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=0'],
             {'99d1ecbf2947464b-0'}, False),
            ('tk2', ['-DGAME_TOTK2=1', '-DGAME_NS2=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=0'],
             {'6b1084b28602c5776ef1485251edf6a2cb695cfb6050fcf02bf4f30b5d0bc6fb-0',
              '69a7a9f20650d9c34b716e26d79fb94da8109ed7a5b29fb83857c6fb213c3390-0'}, True),
            ('totk143', ['-DTOTK_GAME_V143=1', '-UTARGET_OS_IPHONE', '-DTARGET_OS_IPHONE=0'],
             {'0ac9a54938974396-0'}, True),
        )
        all_keys = [
            'f7ee6fe10b925543e905dfc9437ce67dc21a118d465b03bb3c9eccafdf2e33c4-0',
            'd14b1c38f70d2ed8355a18183099d088e798b831f919c8be4d1f797a3cdc2689-0',
            '8df2e4b9effddb1f1a874a09914c37bac8e348df06315925efb3cecc1bddd15c-0',
            'e10312019a4e8c0ea507142e5e0bc42ae8cd3131c180d5cf769a6e890b4ca9c0-0',
            '497030cc168cca360ac7728b0fb1ca59ae18a4970dce2046b4065fbbac141c01-0',
            '99d1ecbf2947464b-0',
            '6b1084b28602c5776ef1485251edf6a2cb695cfb6050fcf02bf4f30b5d0bc6fb-0',
            '69a7a9f20650d9c34b716e26d79fb94da8109ed7a5b29fb83857c6fb213c3390-0',
            '6b1084b28602c5776ef1485251edf6a2cb695cfb6050fcf02bf4f30b5d0bc6fb',    # missing trailing '-'
            '0ac9a54938974396-0',
            '8dd53daeb6d472b328a0fc0ebc3aaf21b9655bbf5063b3808ad7d14be22b4d81-0',   # TK2 FXAA
            '0000000000000000000000000000000000000000000000000000000000000000-0',
        ]
        probe_c = (
            '#include <stdio.h>\n'
            '#include "nvn_obj.h"\n'
            f'{macro.group(0)}\n'
            'typedef struct { const char *key; } FakeFs;\n'
            'int main(void) {\n'
            '    const char *keys[] = {\n' +
            ''.join(f'        "{k}",\n' for k in all_keys) +
            '    };\n'
            '    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {\n'
            '        FakeFs s = { keys[i] }, *fs = &s;\n'
            '        printf("%s %d %d\\n", keys[i], TAA_COMPOSE(fs) ? 1 : 0, MFXUP_COMPOSE(fs) ? 1 : 0);\n'
            '    }\n'
            '    return 0;\n'
            '}\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            src_path = Path(tmp) / 'probe.c'
            exe_path = Path(tmp) / 'probe'
            src_path.write_text(probe_c)
            for label, defines, expected_taa, expect_mfx in cases:
                cmd = [*compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                       *defines, f'-I{nvn}', f'-I{nvn / "include"}', str(src_path), '-o', str(exe_path)]
                res = subprocess.run(cmd, capture_output=True, text=True)
                self.assertEqual(res.returncode, 0, f'{label}: compile failed:\n{res.stderr}')
                out = subprocess.check_output([str(exe_path)], text=True).strip().splitlines()
                got_taa = {k for line in out for k, t, _ in [line.split()] if t == '1'}
                got_mfx = {k for line in out for k, _, m in [line.split()] if m == '1'}
                self.assertEqual(got_taa, expected_taa, f'{label}: TAA_COMPOSE mismatch')
                self.assertEqual(got_mfx, expected_taa if expect_mfx else set(), f'{label}: MFXUP_COMPOSE mismatch')


def body_fn(text, name):
    return re.search(r'static unsigned ' + name + r'\(unsigned canvas_w\) \{.*?\n}', text, re.S).group(0)


if __name__ == '__main__':
    unittest.main()
