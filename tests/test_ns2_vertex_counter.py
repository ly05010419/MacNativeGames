"""The NS2 Edition's visibility counter uses the same subgroup-Ballot reduction as 1.4.3's, in Ampere code (#2547).

Metal has no subgroup builtins in a vertex function: the exact code hash admits this one shader to the existing
singleton-reduction lowering, which is one atomic per passing vertex. Other shaders (shuffle, a vote-dependent output or
an atomic allocation) must not be lowered this way."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


class VertexCounter(unittest.TestCase):
    def test_the_ns2_counter_is_admitted_by_its_exact_code_hash(self):
        source = (ROOT / 'games/totk/tools/totk_xlate/VertexCounterLowering.cs').read_text()
        self.assertIn('D7755AB4D474DB43F180DFCF0DCB4EFD1DCD9E97255D8ACB4C6563B5D3DF89D9', source)
        self.assertRegex(source, r'codeHash\s*!=\s*Switch2InstanceCodeHash')
        self.assertIn('SubgroupLocalInvocationId', source)
        self.assertIn('verified vertex visibility counter: singleton reduction', source)

    def test_the_ns2_shader_is_in_the_games_list(self):
        rows = (ROOT / 'games/totk2/assets/shader_list.tsv').read_text().splitlines()
        shader = '8a7d656af5bec1c95822a805d0b4b3ce98883e1c0b4cf0a11f5a1d38de86f28c'
        self.assertTrue(any(row.startswith(f'V\t{shader}\t') for row in rows), 'the NS2 counter is not in the shared list')


if __name__ == '__main__':
    unittest.main()
