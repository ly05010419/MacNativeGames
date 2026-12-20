"""The clip-z convention: this game never selects one, so NVN's own default has to be the host's.

Hyrule Warriors: Definitive Edition's window was black for every frame. Its UI vertex shader (the one all five draws of
the menu share) ends with

    out.gl_Position.z = fma(in.m_27.z, 2.0, -1.0);

which is the OpenGL convention: a guest z of 0 becomes clip z = -1. Metal clips to 0 <= z <= w, so every draw of the
menu was thrown away before rasterisation, with correct geometry, correct constants and correct textures.

NVN's default depth mode is NEAR_IS_MINUS_W (the OpenGL one). The game never calls nvnDeviceSetDepthMode -- no
"深度模式" line appears in any boot log of this port and the symbol is absent from main -- so that default stands, and
the host has to assume it too. hle_nvn.c only did so for three other games; this port is now in that list, and
totk_shader_rt.m folds the flag into the variant fingerprint, so the old translations stay valid and unused rather than
being silently reused.

These tests check what can be checked without the game running: the gate, the default inside it, and the fingerprint.
They do not check that the screen draws -- that is the shot in CHANGELOG.md section 14.
"""
import re
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

HERE = Path(__file__).resolve().parents[1]
HLE = HERE / 'third_party/d2r_gfx/gfx/nvn/hle_nvn.c'
RT = HERE / 'third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m'


class TheDefaultDepthMode(unittest.TestCase):
    def test_this_game_is_in_the_near_is_minus_w_gate(self):
        source = HLE.read_text()   # the shared file's own text: the gates of every game's branch
        gates = re.findall(r'#if ([^\n]*GAME_BOTW[^\n]*)\n(?:(?!#if |#else)[^\n]*\n)*?(?:#if defined\(GAME_HWDEX\)\n(?:[^\n]*\n)*?#endif\n)?'
                           r'static _Atomic int g_depth_near_minus_w = 1;\n#else\nstatic _Atomic int g_depth_near_minus_w;\n#endif', source)
        self.assertTrue(gates, 'the depth-mode default is no longer shaped as this test reads it')
        self.assertTrue(any('defined(GAME_HWDEX)' in g for g in gates),
                        'this game never calls nvnDeviceSetDepthMode, so it must start at NVN\'s own default')
        view = game_text(HLE)   # and as this game compiles it
        self.assertIn('static _Atomic int g_depth_near_minus_w = 1;', view)
        self.assertNotIn('static _Atomic int g_depth_near_minus_w;', view)

    def test_the_game_token_is_defined_for_this_port(self):
        self.assertIn('#define GAME_HWDEX 1', game_text((HERE / 'runtime/game_version.h')))

    def test_setting_the_mode_still_overrides_the_default(self):
        """The default must not be a constant: a game that does call nvnDeviceSetDepthMode still decides."""
        source = game_text(HLE)
        setter = source[source.index('NVN(nvnDeviceSetDepthMode'):]
        setter = setter[:setter.index('\n')]
        self.assertIn('atomic_store(&g_depth_near_minus_w, m == NVN_DEPTH_MODE_NEAR_IS_MINUS_W)', setter)


class TheFlagReachesTheTranslation(unittest.TestCase):
    def test_the_flag_is_part_of_the_vertex_variant_fingerprint(self):
        """Otherwise flipping it would reuse the metallib translated under the other convention."""
        source = game_text(RT)
        self.assertIn('if (stage == 0) key[@"depth_minus_w"] = @(depth_minus_w);', source)
        fingerprint = source.index('if (stage == 0) key[@"depth_minus_w"]')
        hashed = source.index('CC_SHA256(ad.bytes', fingerprint)
        self.assertLess(fingerprint, hashed, 'the flag must be in the dictionary that is hashed into the variant')

    def test_the_request_carries_the_flag_to_the_translator(self):
        self.assertIn('rq[@"depth_minus_w"] = depth_minus_w ? @YES : @NO;', game_text(RT))

    def test_the_flag_is_read_from_the_nvn_layer(self):
        self.assertIn('int totk_depth_near_minus_w(void);', game_text(RT))
        self.assertIn('int totk_depth_near_minus_w(void) { return atomic_load(&g_depth_near_minus_w); }',
                      game_text(HLE))


if __name__ == '__main__':
    unittest.main()
