"""Regression checks for CP77 native port P0-P2 optimizations."""
import importlib.util
import re
from pathlib import Path
import struct
import tempfile
import unittest

GAME = Path(__file__).resolve().parents[1]


def load_script(name: str):
    path = GAME / 'scripts' / f'{name}.py'
    spec = importlib.util.spec_from_file_location(f'cp77_{name}', path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class Cp77OptimizationTests(unittest.TestCase):
    def test_key_rule_and_chain_alignment(self):
        nvn_ctl = (GAME / 'third_party/d2r_gfx/gfx/nvn/nvn_ctl.h').read_text()
        self.assertIn('nvn2-ctl48-zero-08-20-30', nvn_ctl)
        corpus_py = (GAME / 'scripts/ns2_shader_corpus.py').read_text()
        self.assertIn('nvn2-ctl48-zero-08-20-30', corpus_py)

    def test_redengine_cache_extractor_parses_single_shader_entry(self):
        corpus = load_script('ns2_shader_corpus')
        # Synthetic REDengine4 cache: compute code followed by 0xe0 NVN2 v0xc9 control header
        code = b'\x11' * 0x50
        ctl = bytearray(0xe0)
        ctl[0:8] = b'\x34\x12\x76\x98\xc9\0\0\0'
        struct.pack_into('<I', ctl, 0x30, 0x200)
        struct.pack_into('<I', ctl, 0x44, len(code))
        ctl[0x56] = 5  # compute
        # Varying zeroed words (+0x08..0x0b, +0x20..0x27, +0x30..0x33) must yield same shader_key
        ctl_alt = bytearray(ctl)
        ctl_alt[0x08:0x0c] = b'\xaa\xbb\xcc\xdd'
        ctl_alt[0x20:0x28] = b'\xee' * 8
        self.assertEqual(corpus.shader_key(bytes(ctl), code), corpus.shader_key(bytes(ctl_alt), code))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'engine').mkdir()
            (root / 'engine/shader_test.cache').write_bytes(code + bytes(ctl))
            path, count, shaders = corpus.scan_redengine_cache(root, 'engine/shader_test.cache')
        self.assertEqual(path, 'engine/shader_test.cache')
        self.assertEqual(count, 1)
        self.assertEqual(shaders[0][0], corpus.shader_key(bytes(ctl), code))
        self.assertEqual(shaders[0][1], 5)

    def test_build_shader_libs_opt_and_stamp_flags(self):
        libs = load_script('build_shader_libs')
        self.assertIn('cp77-fm2-fold1-strip1', libs._effective_stamp_flags())
        mtl_src = (GAME / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text()
        self.assertIn('"cp77-fm%d-fold%d-strip%d"', mtl_src)

    def test_sbufq_remains_opt_in_by_default(self):
        mtl_src = (GAME / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text()
        m = re.search(r'static int pool_sbufq_on\(void\)\s*\{[^}]+\}', mtl_src)
        self.assertIsNotNone(m)
        self.assertIn('atoi(e)!=0', m[0].replace(' ', ''))

    def test_memory_cap_helper_and_mfx_cp77_labels(self):
        hle_src = (GAME / 'third_party/d2r_gfx/gfx/nvn/hle_nvn.c').read_text()
        self.assertIn('dm_mem_cap_default_gb', hle_src)
        mfx_src = (GAME / 'third_party/d2r_gfx/gfx/nvn/totk_mfx.m').read_text()
        self.assertIn('g.cp77_mode', mfx_src)
        self.assertIn('"DLSS"', mfx_src)
        self.assertIn('"交换链"', mfx_src)

    def test_logic_op_and_red_log_fixes_present(self):
        skey = (GAME / 'third_party/d2r_gfx/gfx/nvn/nvn_pso_skey.h').read_text()
        self.assertIn('PSO_LOGIC_OP_ENC', skey)
        self.assertIn('PSO_LOGIC_OP_DEC', skey)
        mtl_src = (GAME / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text()
        self.assertNotIn('CP77_DIAG_RED', mtl_src)
        self.assertIn('fn_logic_op', mtl_src)
        self.assertIn('dummy_buf_gpu()', mtl_src)

    def test_oot_leftovers_and_file_write_diagnostics(self):
        frontend = (GAME / 'runtime/frontend.m').read_text()
        self.assertIn('Starting Night City', frontend)
        self.assertIn('mng_active_start(@"cp77"', frontend)
        self.assertIn('TOTK_NO_RAISE', frontend)
        self.assertNotIn('mng_active_start(@"oot"', frontend)
        self.assertNotIn('Starting Hyrule', frontend)
        rt = (GAME / 'third_party/d2r_gfx/gfx/nvn/totk_shader_rt.m').read_text()
        self.assertIn('dm_write_file', rt)
        self.assertIn('dm_file_why()', rt)


if __name__ == '__main__':
    unittest.main()
