"""Offline ARM64 unit tests for Breath of the Wild NS2 (GAME_BOTW2) high-res font rasterization
(TOTK_FONT_RES) and UI capture texture scaling (TOTK_CAPTURE_RES) in games/totk/runtime/bw2_font_capture.h."""
from pathlib import Path
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
import local_paths

TOTK = ROOT / 'games/totk'
RUNTIME = TOTK / 'runtime'
_RETAIL_ELF_ENV = os.environ.get('MNG_BW2_MAIN_ELF', '').strip()
RETAIL_ELF = Path(_RETAIL_ELF_ENV) if _RETAIL_ELF_ENV else local_paths.artifact('work/bw2/totk/extracted/bw2/elf/main.elf')


def _parse_header_words():
    """Extract {off: original_word} for both EditionWord (.text) and Bw2DataWord (.rodata/.data) in bw2_font_capture.h."""
    text = (RUNTIME / 'bw2_font_capture.h').read_text()
    consts = {m.group(1): int(m.group(2), 16)
              for m in re.finditer(r'\b([A-Z][A-Z0-9_]*)\s*=\s*(0x[0-9a-fA-F]+)', text)}
    text_words, data_words = {}, {}
    for match in re.finditer(r'EditionWord\s+\w+\[\]\s*=\s*\{(.*?)\};', text, re.S):
        body = re.sub(r'/\*.*?\*/', '', match.group(1), flags=re.S)
        body = re.sub(r'//.*', '', body)
        for entry in re.findall(r'\{([^{}]+)\}', body):
            parts = [p.strip() for p in entry.split(',')]
            expr, orig = parts[0], int(parts[1].rstrip('uU'), 0)
            if '+' in expr:
                lhs, rhs = (p.strip() for p in expr.split('+', 1))
                off = consts[lhs] + int(rhs, 0)
            elif expr in consts:
                off = consts[expr]
            else:
                off = int(expr.rstrip('uU'), 0)
            text_words[off] = orig
    for match in re.finditer(r'Bw2DataWord\s+\w+\[\]\s*=\s*\{(.*?)\};', text, re.S):
        body = re.sub(r'/\*.*?\*/', '', match.group(1), flags=re.S)
        body = re.sub(r'//.*', '', body)
        for entry in re.findall(r'\{([^{}]+)\}', body):
            parts = [p.strip() for p in entry.split(',')]
            data_words[int(parts[0].rstrip('uU'), 0)] = int(parts[1].rstrip('uU'), 0)
    return text_words, data_words


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64',
                     'executes patched ARM64 veneers natively on Apple Silicon')
class Bw2FontCaptureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required for the ARM64 patch probe')
        cls.tmp = tempfile.TemporaryDirectory()
        cls.probe = Path(cls.tmp.name) / 'test-bw2-font-capture'
        build = subprocess.run(
            [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_BOTW2=1', '-DGAME_NS2=1',
             '-I' + str(RUNTIME),
             '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
             str(ROOT / 'tests/test_bw2_font_capture.c'),
             str(RUNTIME / 'game_patches_ns2.c'),
             '-framework', 'CoreFoundation',
             '-o', str(cls.probe)],
            capture_output=True, text=True)
        if build.returncode:
            cls.tmp.cleanup()
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_probe(self, *args, cwd=None, **env):
        clean_env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
        clean_env['TOTK_REALTIME'] = '0'
        clean_env['TOTK_MOUSE_DIRECT'] = '0'
        clean_env['TOTK_PICKED'] = '0'   # the made-up main has no picked object; tested in test_bw2_picked.py
        clean_env.update(env)
        return subprocess.run([str(self.probe), *args], capture_output=True, text=True,
                              env=clean_env, timeout=60, cwd=cwd or self.tmp.name)

    def test_1440p_native_canvas_passthrough(self):
        res = self.run_probe('1440p', TOTK_OUTPUT_RES='0')
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('0 failures; 1440p', res.stdout)
        self.assertIn('<= 1440p', res.stderr)

    def test_4k_font_and_capture_scaling(self):
        res = self.run_probe('4k')
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('0 failures; 4k', res.stdout)
        self.assertIn('font raster x1.50 for 2160p canvas (36->54, 40->60, 60->90, 160->240)', res.stderr)
        self.assertIn('UI capture textures x3.00 for 2160p canvas', res.stderr)

    def test_5k_font_u8_clamp_and_capture_scaling(self):
        with tempfile.TemporaryDirectory() as app:
            mark = Path(app) / 'extracted/bw2/native-5k'
            mark.parent.mkdir(parents=True)
            mark.write_text('5120x2880\n')
            res = self.run_probe('5k', cwd=app)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('0 failures; 5k', res.stdout)
        self.assertIn('font raster x2.00 for 2880p canvas (36->72, 40->80, 60->120, 160->255)', res.stderr)
        self.assertIn('UI capture textures x4.00 for 2880p canvas', res.stderr)

    def test_typewriter_exact_reveal_timing_across_1440p_4k_5k(self):
        """With constant +2 (and 0) mCharSpace, every CJK glyph reveals on the exact same frame across 1440p, 4K and 5K."""
        res_1440 = self.run_probe('1440p', TOTK_OUTPUT_RES='0')
        self.assertEqual(res_1440.returncode, 0, res_1440.stdout + res_1440.stderr)
        res_4k = self.run_probe('4k')
        self.assertEqual(res_4k.returncode, 0, res_4k.stdout + res_4k.stderr)
        with tempfile.TemporaryDirectory() as app:
            mark = Path(app) / 'extracted/bw2/native-5k'
            mark.parent.mkdir(parents=True)
            mark.write_text('5120x2880\n')
            res_5k = self.run_probe('5k', cwd=app)
        self.assertEqual(res_5k.returncode, 0, res_5k.stdout + res_5k.stderr)

        def parse_reveals(stdout):
            parsed = {}
            for line in stdout.splitlines():
                m = re.match(r'^reveal \S+ (space=\d+): (.+)$', line)
                if m:
                    parsed[m.group(1)] = m.group(2)
            return parsed

        r1440 = parse_reveals(res_1440.stdout)
        r4k = parse_reveals(res_4k.stdout)
        r5k = parse_reveals(res_5k.stdout)
        self.assertEqual(set(r1440), {'space=2', 'space=0'})
        self.assertEqual(r4k, r1440, f'4K reveal timing drifted from 1440p: {r4k} != {r1440}')
        self.assertEqual(r5k, r1440, f'5K reveal timing drifted from 1440p: {r5k} != {r1440}')

    def test_capture_min_width_override(self):
        res = self.run_probe('4k', TOTK_CAPTURE_MIN_W='85')
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('0 failures; 4k', res.stdout)

    def test_kill_switches(self):
        font_off = self.run_probe('font-off', TOTK_FONT_RES='0')
        self.assertEqual(font_off.returncode, 0, font_off.stdout + font_off.stderr)
        self.assertIn('0 failures; font-off', font_off.stdout)
        self.assertIn('TOTK_FONT_RES=0', font_off.stderr)

        cap_off = self.run_probe('capture-off', TOTK_CAPTURE_RES='0')
        self.assertEqual(cap_off.returncode, 0, cap_off.stdout + cap_off.stderr)
        self.assertIn('0 failures; capture-off', cap_off.stdout)
        self.assertIn('TOTK_CAPTURE_RES=0', cap_off.stderr)

    def test_retail_word_mismatch_rejected(self):
        cases = (
            ('1290060', 'font raster code differs'),
            ('1290778', 'font raster code differs'),
            ('12963f0', 'font raster code differs'),
            ('12963f8', 'font raster code differs'),
            ('c11760', 'font raster code differs'),
            ('c11a40', 'font raster code differs'),
            ('c11a44', 'font raster code differs'),
            ('c12064', 'font raster code differs'),
            ('340a0', 'font raster code differs'),
            ('17ffd00', 'font table relocations differ'),
            ('1e29520', 'font size tables differ'),
            ('1e29610', 'font size tables differ'),
            ('1e2ab90', 'font reference table differs'),
            ('1e2abc4', 'font reference table differs'),
            ('c15f14', 'UI capture code differs'),
            ('c15f50', 'UI capture code differs'),
            ('c168b4', 'UI capture code differs'),
            ('c168b8', 'UI capture code differs'),
            ('c16914', 'UI capture code differs'),
        )
        for off, msg in cases:
            with self.subTest(off=off):
                res = self.run_probe('mismatch', off)
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn(f'runtime_fail: Breath of the Wild NS2: {msg}', res.stdout)

    def test_occupied_veneer_and_data_page_rejected(self):
        for off, msg in ((976, 'font typing veneer space in use'),
                         (1083, 'font typing veneer space in use'),
                         (1088, 'UI capture veneer space in use'),
                         (1219, 'UI capture veneer space in use')):
            with self.subTest(veneer_off=off):
                res = self.run_probe('tail-in-use', str(off))
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn(msg, res.stdout)
        for off in (0, 240 * 4, 3071 * 4):
            with self.subTest(data_off=off):
                res = self.run_probe('data-in-use', str(off))
                self.assertEqual(res.returncode, 3, res.stdout + res.stderr)
                self.assertIn('font typing data-page table in use', res.stdout)

    @unittest.skipUnless(RETAIL_ELF.is_file(), 'retail bw2 main.elf not present locally (set MNG_BW2_MAIN_ELF or mng.artifacts)')
    def test_matches_retail_main_elf(self):
        """When local retail bw2 main.elf is present, verify every checked .text/.rodata/.data word byte-for-byte."""
        elf = RETAIL_ELF.read_bytes()
        text_words, data_words = _parse_header_words()
        self.assertGreaterEqual(len(text_words), 38)
        self.assertEqual(len(data_words), 5 + 32 + 8)
        # Verify ELF segment mapping (file_off == vaddr + 0x1000) before reading.
        e_phoff = struct.unpack_from('<Q', elf, 32)[0]
        e_phentsize, e_phnum = struct.unpack_from('<HH', elf, 54)
        segs = []
        for i in range(e_phnum):
            p_type, _, p_off, p_vaddr, _, p_filesz, _, _ = struct.unpack_from('<IIQQQQQQ', elf, e_phoff + i * e_phentsize)
            if p_type == 1:
                segs.append((p_vaddr, p_vaddr + p_filesz, p_off))

        def read_u32(va):
            for lo, hi, foff in segs:
                if lo <= va and va + 4 <= hi:
                    return struct.unpack_from('<I', elf, foff + (va - lo))[0]
            raise AssertionError(f'va {va:#x} outside PT_LOAD')

        for off, expected in sorted({**text_words, **data_words}.items()):
            got = read_u32(off)
            self.assertEqual(got, expected, f'main+{off:#x}: retail {got:#010x} != header {expected:#010x}')


if __name__ == '__main__':
    unittest.main()
