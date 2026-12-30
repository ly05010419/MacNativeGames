"""Tears of the Kingdom NS2 (GAME_TOTK2) uses the Metal 4 pipeline archive on macOS (PSO4_BUILT).

nvn_pso4_fn.h turns PSO4_BUILT on for GAME_TOTK2 on macOS only (never on iOS, never for NS1 TOTK/BotW or other Switch 2
games). Every runtime shader/variant producer that feeds pso_new or cs_new_ goes through lib_fn (including totk_ssao.h's
Mac shadow pre-pass patch), and TOTK_PSO_MTL4=0 skips the app's m4-* prebuilt entries in par_load_prebuilt so A/B runs
cleanly revert to the legacy MTLBinaryArchive path."""
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
SHARED_NVN = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn'


def preprocess_defines(flags):
    """Macro definitions emitted by preprocessing nvn_pso4_fn.h's PSO4_BUILT guard with the given clang flags."""
    header = (SHARED_NVN / 'nvn_pso4_fn.h').read_text()
    # Keep only the first #if ... #endif block (the PSO4_BUILT guard) without importing <Metal/Metal.h>.
    lines = []
    for line in header.splitlines():
        if line.startswith('#if '):
            lines.append(line)
        elif lines:
            lines.append(line)
            if line.startswith('#endif'):
                break
    out = subprocess.run(['clang', '-E', '-dM', '-x', 'c', *flags, '-'], input='\n'.join(lines) + '\n',
                         capture_output=True, text=True, check=True)
    return out.stdout


class Tk2Pso4Built(unittest.TestCase):
    @unittest.skipUnless(sys.platform == 'darwin', 'needs clang')
    def test_pso4_built_guard_for_games_and_platforms(self):
        cases = [
            (['-DTARGET_OS_IPHONE=0', '-DGAME_TOTK2=1', '-DGAME_NS2=1'], True),
            (['-DTARGET_OS_IPHONE=0', '-DGAME_OOT=1'], True),
            (['-DTARGET_OS_IPHONE=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1'], False),
            (['-DTARGET_OS_IPHONE=1', '-DGAME_OOT=1'], False),
            (['-DTARGET_OS_IPHONE=0', '-DTOTK_GAME_V143=1'], False),
            (['-DTARGET_OS_IPHONE=0', '-DGAME_BOTW=1', '-DGAME_BOTW190=1'], False),
            (['-DTARGET_OS_IPHONE=0', '-DGAME_DKB=1', '-DGAME_NS2=1'], False),
            (['-DTARGET_OS_IPHONE=0', '-DGAME_POKOPIA=1', '-DGAME_NS2=1'], False),
            (['-DTARGET_OS_IPHONE=0', '-DGAME_BOTW2=1', '-DGAME_NS2=1'], True),
            (['-DTARGET_OS_IPHONE=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1'], False),
            (['-DTARGET_OS_IPHONE=0', '-DGAME_SPLR=1', '-DGAME_NS2=1'], False),
        ]
        for flags, expected in cases:
            with self.subTest(flags=flags):
                macros = preprocess_defines(flags)
                self.assertEqual('#define PSO4_BUILT 1' in macros, expected)

    def test_ssao_patch_notes_function_via_lib_fn(self):
        ssao = (NVN / 'totk_ssao.h').read_text()
        patch = ssao[ssao.index('static NSString *ssao_patch('):]
        self.assertIn('lib_fn(pl, entry_name)', patch)
        self.assertNotIn('[pl newFunctionWithName:entry_name]', patch)

    def test_totk_pso_mtl4_zero_skips_m4_prebuilt_entries(self):
        par = (SHARED_NVN / 'totk_pipeline_archive.h').read_text()
        prebuilt = par[par.index('static NSUInteger par_load_prebuilt('):par.index('static int par_open_identity(')]
        self.assertIn('if (!par4_on() && par4_name(c[1])) continue;', prebuilt)
        self.assertLess(prebuilt.index('if (!par4_on() && par4_name(c[1])) continue;'),
                        prebuilt.index('if ([listed containsObject:c[0]])'))

    def test_tk2_shader_and_variant_producers_use_lib_fn(self):
        mtl = (NVN / 'nvn_mtl.m').read_text()
        for fn_head in (
            'static NSString *quad_discard_load(',
            'static id<MTLFunction> fs_fn_border_with(',
            'static id<MTLFunction> fs_fn_fbread_slow(',
            'static id<MTLFunction> vs_fn_variant(',
            'static id<MTLFunction> fs_fn_without_depth(',
            'static id<MTLFunction> fs_fn_mfx(',
            'static id<MTLFunction> fn_retype_outputs(',
            'static int frmw_use_lowered(',
        ):
            pos = 0
            while True:
                start = mtl.index(fn_head, pos)
                line_end = mtl.index('\n', start)
                if mtl[start:line_end].rstrip().endswith('{'):
                    break
                pos = line_end
            body = mtl[start:mtl.index('\n}\n', start)]
            self.assertIn('lib_fn(', body, fn_head)


if __name__ == '__main__':
    unittest.main()
