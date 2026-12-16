"""Verify FEFW support_buffer._m5[..].x fold parity between build_shader_libs.py and nvn_mtl.m."""
import importlib.util
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parent.parent
BUILD_SHADERS = ROOT / 'games/fefw/scripts/build_shader_libs.py'
NVN_MTL = ROOT / 'games/fefw/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'


def _load_build_shader_libs():
    spec = importlib.util.spec_from_file_location('fefw_build_shader_libs', BUILD_SHADERS)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _extract_runtime_pattern() -> str:
    src = NVN_MTL.read_text(encoding='utf-8')
    m = re.search(
        r'msl_fold_support_buffer.*?regularExpressionWithPattern:@"([^"]+)"',
        src,
        re.DOTALL,
    )
    assert m, 'Could not locate msl_fold_support_buffer regex in nvn_mtl.m'
    # Unescape Objective-C string literal backslashes
    return m.group(1).replace('\\\\', '\\')


class TestFefwSupportFoldParity(unittest.TestCase):
    def test_build_and_runtime_fold_match(self):
        mod = _load_build_shader_libs()
        rt_re = re.compile(_extract_runtime_pattern())
        samples = [
            'float s = (*spvDescriptorSet0.support_buffer)._m5[0].x * uv.x;',
            'float s = support_buffer._m5[idx + 1u].x + support_buffer._m5[72].x;',
            'float keep = (*spvDescriptorSet0.support_buffer)._m5[0].y;',
            'float other = support_buffer._m4[0].x;',
            'float plain = 42.0;',
        ]
        for sample in samples:
            self.assertEqual(mod.fold_support_buffer(sample), rt_re.sub('1.0', sample))
        self.assertEqual(
            mod.fold_support_buffer(samples[0]),
            'float s = 1.0 * uv.x;',
        )
        self.assertEqual(
            mod.fold_support_buffer(samples[1]),
            'float s = 1.0 + 1.0;',
        )
        self.assertEqual(mod.fold_support_buffer(samples[2]), samples[2])
        self.assertEqual(mod.fold_support_buffer(samples[3]), samples[3])

    def test_default_build_flags_match_o1_safe(self):
        mod = _load_build_shader_libs()
        self.assertEqual(mod.METAL_FLAGS, mod.METAL_FLAGS_O1_SAFE)


if __name__ == '__main__':
    unittest.main()
