"""HDR / EDR on Breath of the Wild 1.9.0 (f7ee6fe1) and NS2 (8df2e4b9) (totk_hdr_compose.h): the scene compose HDR
twins, drawn on the GPU by tests/botw_hdr_compose_probe.m, plus offline wiring checks for GAME_BOTW2. The compose MSL
is translated from the player's game, so it is not in the repository: BOTW190_SHADER_SEED / BW2_SHADER_SEED /
TOTK143_SHADER_SEED name the shader-seed folders (defaults under games/totk/build/shader-seed/)."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
BOTW_SEED = Path(os.environ.get('BOTW190_SHADER_SEED', ROOT / 'games/totk/build/shader-seed/botw190'))
BW2_SEED = Path(os.environ.get('BW2_SHADER_SEED', ROOT / 'games/totk/build/shader-seed/bw2'))
TOTK_SEED = Path(os.environ.get('TOTK143_SHADER_SEED', ROOT / 'games/totk/build/shader-seed/v143'))
BOTW_COMPOSE = 'f7ee6fe10b925543e905dfc9437ce67dc21a118d465b03bb3c9eccafdf2e33c4-b7530f698e76_b.metal'
BW2_COMPOSE = '8df2e4b9effddb1f1a874a09914c37bac8e348df06315925efb3cecc1bddd15c-b7530f698e76_b.metal'
TOTK_COMPOSE = '0ac9a54938974396134d911dc0f29c79ce43e3d8cd50b11ee8b85a48ead6d2a5-b7530f698e76_b.metal'


def hdr_capture_branch(guard):
    render = (NVN / 'totk_hdr_render.h').read_text()
    start = render.index(guard, render.index('static void hdr_capture'))
    body = render[start + len(guard):]
    end = min(i for i in (body.find('\n#elif'), body.find('\n#else'), body.find('\n#endif')) if i >= 0)
    return body[:end]


def build_compose_probe(directory):
    probe = Path(directory) / 'probe'
    built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/botw_hdr_compose_probe.m'), '-framework', 'Foundation',
                            '-framework', 'Metal', '-o', str(probe)], capture_output=True, text=True, timeout=120)
    return probe, built


@unittest.skipUnless(sys.platform == 'darwin', 'Metal probe')
@unittest.skipUnless((BOTW_SEED / BOTW_COMPOSE).is_file(), 'no BotW 1.9.0 shader seed (BOTW190_SHADER_SEED)')
class BotwHdrCompose(unittest.TestCase):
    def test_compose_twin(self):
        with tempfile.TemporaryDirectory() as directory:
            probe, built = build_compose_probe(directory)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            command = [str(probe), str(BOTW_SEED / BOTW_COMPOSE)]
            for other in (TOTK_SEED / TOTK_COMPOSE, BW2_SEED / BW2_COMPOSE):
                if other.is_file():
                    command.append(str(other))
            result = subprocess.run(command, capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('pass: BotW 1.9.0 HDR compose', result.stdout)

    def test_final_copy_keys(self):
        # hdr_capture keeps the FP16 canvas only at the game's last copy into the presented image; a key that names no
        # shader of the game means HDR never reaches the screen (the surface stays SDR with no error).
        block = hdr_capture_branch('#ifdef GAME_BOTW190')
        keys = re.findall(r'"([0-9a-f]{64})-"', block)
        self.assertEqual(len(keys), 2, block)
        for key in keys:
            self.assertTrue(list(BOTW_SEED.glob(key + '-*.metal')), f'{key} is not a BotW 1.9.0 shader')
        # the fragment is a plain copy of one texture: the canvas, which carries the FP16 companion
        fragment = (BOTW_SEED / (keys[0] + '-b7530f698e76_b.metal')).read_text()   # keys[0]: the fragment (sh[1])
        self.assertIn('fragment', fragment)
        self.assertEqual(len(re.findall(r'texture2d<float>', fragment)), 1, fragment)


@unittest.skipUnless(sys.platform == 'darwin', 'Metal probe')
@unittest.skipUnless((BW2_SEED / BW2_COMPOSE).is_file(), 'no BotW NS2 shader seed (BW2_SHADER_SEED)')
class Botw2HdrCompose(unittest.TestCase):
    def test_compose_twin(self):
        with tempfile.TemporaryDirectory() as directory:
            probe, built = build_compose_probe(directory)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            command = [str(probe), '--bw2', str(BW2_SEED / BW2_COMPOSE)]
            for other in (BOTW_SEED / BOTW_COMPOSE, TOTK_SEED / TOTK_COMPOSE):
                if other.is_file():
                    command.append(str(other))
            result = subprocess.run(command, capture_output=True, text=True, timeout=120)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('pass: BotW NS2 HDR compose', result.stdout)

    def test_final_copy_keys_and_clamp_free_fxaa(self):
        block = hdr_capture_branch('#elif defined(GAME_BOTW2)')
        keys = re.findall(r'"([0-9a-f]{64})-"', block)
        self.assertEqual(len(keys), 2, block)
        for key in keys:
            self.assertTrue(list(BW2_SEED.glob(key + '-*.metal')), f'{key} is not a BotW NS2 shader')
        fragment = (BW2_SEED / (keys[0] + '-b7530f698e76_b.metal')).read_text()   # keys[0]: fragment d1425740
        vertex = (BW2_SEED / (keys[1] + '-b7530f698e76_b.metal')).read_text()     # keys[1]: vertex 01a7cc4e
        self.assertIn('fragment', fragment)
        self.assertIn('vertex', vertex)
        self.assertEqual(len(re.findall(r'texture2d<float>', fragment)), 1, fragment)
        # a2047493 (FXAA/upscale) has no 0..1 colour clamp, so no postprocess HDR twin (kind == 2) is needed
        fxaa = (BW2_SEED / 'a2047493adbd566afca670cd8305c2a6bf52cec94c96cf258aeac267c21fcd5d-b7530f698e76_b.metal').read_text()
        self.assertNotIn('clamp(', fxaa)
        self.assertNotIn('saturate(', fxaa)


@unittest.skipUnless(sys.platform == 'darwin', 'Mac HDR wiring probe')
class Botw2HdrWiring(unittest.TestCase):
    def test_bw2_availability_twin_kind_and_shadow_formats(self):
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / 'wiring.m'
            exe = Path(directory) / 'wiring'
            src.write_text(f'''
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <assert.h>
#define TOTK_HDR_FRONTEND 1
#include "{NVN / 'totk_hdr.h'}"
#include "{NVN / 'totk_hdr_compose.h'}"
static int hdr_shadow_format_probe(MTLPixelFormat f) {{
#if defined(GAME_BOTW190) || defined(GAME_BOTW2)
    if (f == MTLPixelFormatRGB10A2Unorm) return 1;
#endif
    return f == MTLPixelFormatRG11B10Float;
}}
int main(void) {{
    @autoreleasepool {{
#ifdef GAME_BOTW2
        assert(totk_hdr_available() == 1);
        assert(hdr_twin_kind(@BW2_HDR_COMPOSE_KEY "b7530f698e76_b") == 1);
        assert(hdr_twin_kind(@"a2047493adbd566afca670cd8305c2a6bf52cec94c96cf258aeac267c21fcd5d-b7530f698e76_b") == 0);
        assert(hdr_twin_kind(@BOTW_HDR_COMPOSE_KEY "b7530f698e76_b") == 0);
        assert(hdr_twin_kind(@TOTK_HDR_COMPOSE_KEY "b7530f698e76_b") == 0);
        assert(hdr_shadow_format_probe(MTLPixelFormatRG11B10Float) == 1);
        assert(hdr_shadow_format_probe(MTLPixelFormatRGB10A2Unorm) == 1);
        assert(hdr_shadow_format_probe(MTLPixelFormatRGBA8Unorm_sRGB) == 0);
#elif defined(GAME_TOTK2)
        assert(totk_hdr_available() == 1);
        assert(hdr_twin_kind(@BW2_HDR_COMPOSE_KEY "b7530f698e76_b") == 0);
        assert(hdr_twin_kind(@BOTW_HDR_COMPOSE_KEY "b7530f698e76_b") == 0);
        assert(hdr_shadow_format_probe(MTLPixelFormatRGB10A2Unorm) == 0);
#elif defined(GAME_BOTW160)
        assert(totk_hdr_available() == 0);
        assert(hdr_shadow_format_probe(MTLPixelFormatRGB10A2Unorm) == 0);
#endif
    }}
    return 0;
}}
''')
            for flags in (['-DGAME_BOTW2=1', '-DGAME_NS2=1'], ['-DGAME_TOTK2=1', '-DGAME_NS2=1'],
                          ['-DGAME_BOTW=1', '-DGAME_BOTW160=1']):
                built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                                        *flags, str(src), '-framework', 'Foundation', '-framework', 'Metal',
                                        '-o', str(exe)], capture_output=True, text=True, timeout=60)
                self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
                ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
                self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_bw2_swapchain_copy_and_sdr_domain_gate(self):
        # Verify hdr_capture's BW2 keys match the non-blended RGBA8_sRGB (0x47) swapchain pipeline in shader_list.tsv.
        block = hdr_capture_branch('#elif defined(GAME_BOTW2)')
        keys = re.findall(r'"([0-9a-f]{64})-"', block)
        self.assertEqual(len(keys), 2, block)
        fs_key, vs_key = keys[0], keys[1]
        tsv = (ROOT / 'games/botw2/assets/shader_list.tsv').read_text()
        self.assertIn(f'R\t{vs_key}-b7530f698e76_b:{fs_key}-b7530f698e76_b:0001z36.47z27.01z7.0fz47.22z3f.20z8f.\t', tsv)
        # Verify totk_hdr_shadow.h promotes both RG11B10Float and RGB10A2Unorm on GAME_BOTW2.
        shadow = (NVN / 'totk_hdr_shadow.h').read_text()
        self.assertIn('#if defined(GAME_BOTW190) || defined(GAME_BOTW2)\n    if(f==MTLPixelFormatRGB10A2Unorm)return 1;', shadow)
        # Verify botw_color_domain_note gates fs->hdr_compose by g_hdr_frame_enabled so SDR stays BOTW_COLOR_SDR when HDR is off.
        mtl = (NVN / 'nvn_mtl.m').read_text()
        note = mtl[mtl.index('static void botw_color_domain_note('):]
        note = note[:note.index('\n}\n')]
        self.assertIn('fs->hdr_compose && atomic_load(&g_hdr_frame_enabled)', note)


if __name__ == '__main__':
    unittest.main()
