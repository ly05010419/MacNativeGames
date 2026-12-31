"""Tests for Breath of the Wild NS2 Edition (GAME_BOTW2, 417ADA05F4C747CD) built-in cheats."""
import json
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import unittest

TESTS_DIR = pathlib.Path(__file__).resolve().parent
if str(TESTS_DIR) not in sys.path:
    sys.path.insert(0, str(TESTS_DIR))
import local_paths

ROOT = TESTS_DIR.parent
MAKE_MNG_CHEATS = ROOT / 'games/totk/scripts/make_mng_cheats.py'
CHEATS_MNG_H = ROOT / 'games/totk/runtime/cheats_mng.h'
BW2_BIN = ROOT / 'games/botw2/assets/rewritten-words/bw2.bin'
BW2_RUNTIME_SITES = ROOT / 'games/totk/scripts/bw2_runtime_sites.txt'
BW2_PROBE_C = ROOT / 'games/totk/tests/cheats/bw2_cheats_probe.c'
CHEAT_VM_C = ROOT / 'games/totk/runtime/cheat_vm.c'
RUNTIME_INC = ROOT / 'games/totk/runtime'


def _resolve_retail_main_elf() -> pathlib.Path:
    env = os.environ.get('MNG_BW2_MAIN_ELF', '').strip()
    if env:
        return pathlib.Path(env)
    return local_paths.artifact('work/bw2/totk/extracted/bw2/elf/main.elf')


RETAIL_MAIN_ELF = _resolve_retail_main_elf()

BW2_CODE_END = 0x16627f0
BW2_ELF_TEXT_FILE_OFF = 0x1000

EXPECTED_BW2_SECTIONS = [
    ('MacNativeGames', 'MacNativeGames 自带'),
    ('MNG: Equipment Never Wears Out', '武器、弓和盾的耐久不减'),
    ('MNG: Invincible (Including Ice Water)', '生命不减（含冰水）'),
    ('MNG: Infinite Stamina', '无限耐力'),
    ('MNG: Infinite Arrows', '箭矢不减'),
    ('MNG: Master Sword Never Loses Energy', '大师剑不耗能（瞬间充能）'),
    ('MNG: Instant Champion Abilities', '四英杰技能无冷却'),
    ('MNG: Items & Materials Never Decrease', '消耗品和素材不减'),
    ('MNG: Rupees Never Decrease', '消费卢比不减'),
    ('MNG: One-Hit Kill', '一击必杀'),
    ('MNG: Move Speed 1.5x', '移动速度 1.5 倍'),
    ('MNG: Moon Jump', '月亮跳（空中无限跳）'),
    ('MNG: Freeze Time of Day', '冻结昼夜时间'),
]


def parse_bw2_sites(cheat_text: str):
    """Return {section_name: [(off, retail_word, new_word), ...]} verifying every 04000000 is 14050000-guarded."""
    sections = {}
    for block in cheat_text.split('[')[1:]:
        name, body = block.split(']', 1)
        words = body.split()
        sites = []
        guard_stack = []
        i = 0
        while i < len(words):
            op = words[i]
            if op == '14050000':
                guard_stack.append((int(words[i + 1], 16), int(words[i + 2], 16)))
                i += 3
            elif op == '04000000':
                off = int(words[i + 1], 16)
                new_w = int(words[i + 2], 16)
                matches = [ret for g_off, ret in guard_stack if g_off == off]
                if not matches:
                    raise AssertionError(f'{name}: write at {off:#x} has no active 14050000 retail guard')
                sites.append((off, matches[-1], new_w))
                i += 3
            elif op == '20000000':
                if not guard_stack:
                    raise AssertionError(f'{name}: unmatched 20000000')
                guard_stack.pop()
                i += 1
            else:
                raise AssertionError(f'{name}: unexpected opcode {op} at word {i}')
        if guard_stack:
            raise AssertionError(f'{name}: unclosed 14050000 guards')
        sections[name] = sites
    return sections


class TestBw2BuiltInCheats(unittest.TestCase):
    def _bw2_text(self) -> str:
        return subprocess.check_output(
            [sys.executable, str(MAKE_MNG_CHEATS), '--text', '--build', 'bw2'],
            text=True,
        )

    def test_make_mng_cheats_check_passes(self):
        proc = subprocess.run([sys.executable, str(MAKE_MNG_CHEATS), '--check'], capture_output=True, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

    def test_bw2_sections_guards_bounds_and_zero_collisions(self):
        text = self._bw2_text()
        titles = re.findall(r'^\[(.*)\]$', text, re.M)
        self.assertEqual(titles, [en for en, _ in EXPECTED_BW2_SECTIONS])

        # Verify Chinese names appear in the GAME_BOTW2 branch of mng_cheat_names_zh[].
        header = CHEATS_MNG_H.read_text()
        zh_table = header[header.index('mng_cheat_names_zh[] = {'):]
        bw2_zh_start = zh_table.index('defined(GAME_BOTW2)')
        bw2_zh = zh_table[bw2_zh_start:zh_table.index('#else', bw2_zh_start)]
        for en, zh in EXPECTED_BW2_SECTIONS:
            self.assertIn(f'"{en}"', bw2_zh)
            self.assertIn(f'"{zh}"', bw2_zh)

        # Load forbidden addresses: bw2.bin rewritten words + bw2_runtime_sites.txt.
        sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
        import rewritten_words
        _, rw_words = rewritten_words.decode(BW2_BIN.read_bytes())
        rw_set = set(rw_words.keys()) if isinstance(rw_words, dict) else set(rw_words)
        rt_set = {
            int(line.strip(), 16)
            for line in BW2_RUNTIME_SITES.read_text().splitlines()
            if line.strip() and not line.startswith('#')
        }

        sections = parse_bw2_sites(text)
        self.assertEqual(sections['MacNativeGames'], [])
        seen_offsets = {}
        for name, sites in sections.items():
            if name == 'MacNativeGames':
                continue
            self.assertGreater(len(sites), 0, name)
            for off, retail_w, new_w in sites:
                self.assertEqual(off % 4, 0, f'{name}: unaligned {off:#x}')
                self.assertLess(off + 4, BW2_CODE_END, f'{name}: {off:#x} outside .text')
                self.assertNotEqual(retail_w, new_w, f'{name}: no-op patch at {off:#x}')
                self.assertNotIn(off, rw_set, f'{name}: {off:#x} collides with bw2.bin')
                self.assertNotIn(off, rt_set, f'{name}: {off:#x} collides with bw2_runtime_sites.txt')
                self.assertNotIn(off, seen_offsets, f'{name}: {off:#x} overlaps {seen_offsets.get(off)}')
                # Any emitted B/BL must stay inside retail .text (no code caves).
                if (new_w & 0x7C000000) == 0x14000000:
                    rel = new_w & 0x03FFFFFF
                    if rel & 0x02000000:
                        rel -= 0x04000000
                    target = off + rel * 4
                    self.assertGreaterEqual(target, 0, f'{name}: B/BL at {off:#x} underflows .text')
                    self.assertLess(target, BW2_CODE_END, f'{name}: B/BL at {off:#x} targets cave {target:#x}')
                seen_offsets[off] = name

    @unittest.skipUnless(sys.platform == 'darwin', 'compiled with xcrun clang on macOS')
    def test_bw2_cheats_probe_vm_apply_guard_and_restore(self):
        with tempfile.TemporaryDirectory() as td:
            probe_bin = pathlib.Path(td) / 'bw2_cheats_probe'
            cmd = [
                'xcrun', 'clang', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=undefined', '-fno-sanitize-recover=all',
                '-DGAME_BOTW2=1', f'-I{RUNTIME_INC}',
                str(BW2_PROBE_C), str(CHEAT_VM_C), '-o', str(probe_bin),
            ]
            build = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(probe_bin)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            payload = json.loads(run.stdout.strip())
            self.assertEqual(payload['build'], '417ADA05F4C747CD')
            self.assertEqual(payload['cheats'], 12)
            self.assertEqual(payload['failures'], 0)
            self.assertGreater(payload['checks'], 100)

    def test_bw2_retail_words_match_main_elf_when_present(self):
        retail_elf = _resolve_retail_main_elf()
        if not retail_elf.is_file():
            self.skipTest('local retail bw2 main.elf not configured (set MNG_BW2_MAIN_ELF or mng.artifacts)')
        sections = parse_bw2_sites(self._bw2_text())
        checked = 0
        with retail_elf.open('rb') as f:
            for name, sites in sections.items():
                for off, retail_w, _ in sites:
                    f.seek(BW2_ELF_TEXT_FILE_OFF + off)
                    raw = f.read(4)
                    self.assertEqual(len(raw), 4, f'{name}: short read at {off:#x}')
                    actual_w = struct.unpack('<I', raw)[0]
                    self.assertEqual(
                        actual_w, retail_w,
                        f'{name} @ {off:#x}: main.elf has {actual_w:#010x}, cheat guards {retail_w:#010x}',
                    )
                    checked += 1
        self.assertEqual(checked, 42)


if __name__ == '__main__':
    unittest.main()
