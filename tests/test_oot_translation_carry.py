"""A translator change that touches only shaders with one instruction keeps the other translations
(games/oot/scripts/translation_carry.py). Synthetic files only."""
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'games/oot/scripts'))
import translation_carry as carry   # noqa: E402

ROW = dict(from_chain='old-chain', from_code='1' * 64, to_chain='new-chain', to_code='2' * 64, opcode=0x886)


def context(chain, code, depth):
    return f'{chain}-{code[:4]}-{depth}'


def instruction(opcode):
    return struct.pack('<IIII', 0x7000 | opcode, 0, 0, 0)


class Carry(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.old = self.root / context('old-chain', '1' * 64, 'd')
        self.new = self.root / context('new-chain', '2' * 64, 'd')
        self.old.mkdir()
        self.plain, self.voted = 'a' * 64, 'b' * 64
        self.shader(self.plain, [instruction(0x806), instruction(0x94d)])
        self.shader(self.voted, [instruction(0x812), instruction(0x886)])

    def shader(self, key, code, separators=(',', ':')):
        name = key + '-' + '0' * 12
        (self.old / f'{name}.code').write_bytes(b'\0' * 0x80 + b''.join(code))
        (self.old / f'{name}_b.metal').write_text('msl ' + key)
        (self.old / f'{name}.res.json').write_text('{}')
        (self.old / f'{name}_b.json').write_text(json.dumps(dict(chain='old-chain', key=name + '_b', entry='main0'), separators=separators))
        (self.old / f'{key}.variants').write_text(json.dumps([dict(variant=name, request='r', answers={})]))

    def run_carry(self, chain='new-chain', code='2' * 64):
        return carry.carry_unchanged(self.root, context, chain, code, 'd', (ROW,))

    def test_only_shaders_with_the_instruction_are_left_to_translate(self):
        self.assertEqual(self.run_carry(), (1, 1))
        name = self.plain + '-' + '0' * 12
        self.assertEqual((self.new / f'{name}_b.metal').read_text(), 'msl ' + self.plain)
        self.assertEqual(json.loads((self.new / f'{name}_b.json').read_text())['chain'], 'new-chain')
        self.assertEqual(json.loads((self.new / f'{self.plain}.variants').read_text())[0]['request'], 'r')
        self.assertFalse([p.name for p in self.new.iterdir() if p.name.startswith(self.voted)])
        self.assertEqual(json.loads((self.old / f'{name}_b.json').read_text())['chain'], 'old-chain')   # the old cache stays

    def test_a_reflection_as_the_translator_writes_it_is_kept_too(self):
        self.shader('c' * 64, [instruction(0x94d)], (', ', ': '))   # the runtime writes those it changed without spaces
        self.assertEqual(self.run_carry(), (2, 1))
        text = (self.new / ('c' * 64 + '-' + '0' * 12 + '_b.json')).read_text()
        self.assertIn('"chain": "new-chain"', text)

    def test_another_translator_or_chain_carries_nothing(self):
        self.assertIsNone(self.run_carry(code='3' * 64))
        self.assertIsNone(self.run_carry(chain='other-chain'))
        self.assertFalse(self.new.exists())

    def test_a_cache_already_there_is_kept(self):
        self.new.mkdir()
        self.assertIsNone(self.run_carry())
        self.assertEqual(list(self.new.iterdir()), [])

    def test_a_variant_with_a_file_missing_is_translated_again(self):
        (self.old / (self.plain + '-' + '0' * 12 + '_b.metal')).unlink()
        self.assertEqual(self.run_carry(), (0, 2))

    def test_a_row_is_for_this_repositorys_translator(self):
        """A row of another chain or program would silently carry nothing: every player translates everything again."""
        # a Python of its own: another test module may have imported another game's script of the same name
        ask = ('import sys; sys.path.insert(0, sys.argv[1]); import prepare_ns2_seed as seed; '
               'print(seed.CHAIN, seed.code_sha256(sys.argv[2]))')
        now = tuple(subprocess.run([sys.executable, '-B', '-c', ask, str(ROOT / 'games/oot/scripts'),
                                    str(ROOT / 'games/oot/prebuilt/macos-arm64/totk_xlate')],
                                   capture_output=True, text=True, check=True).stdout.split())
        self.assertIn(now, [(r['to_chain'], r['to_code']) for r in carry.CARRY])


if __name__ == '__main__':
    unittest.main()
