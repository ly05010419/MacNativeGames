"""重写来源校验回归：使用合成字节，不读取游戏文件。"""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'third_party/d2r'))
import provenance as p


class ProvenanceTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.tools = self.root / 'tools'; self.tools.mkdir()
        self.out = self.root / 'out'; self.out.mkdir()
        self.source = self.root / 'main'; self.source.write_bytes(b'original module fixture')
        for tool in p.TOOLS:
            (self.tools / tool).write_text('fixture: ' + tool)
        for ext in p.OUTPUTS:
            (self.out / ('main.' + ext)).write_text('fixture: ' + ext)
        self.deps = patch.object(p, 'dependencies', return_value={'capstone': 'test', 'lz4': 'test'})
        self.deps.start(); self.addCleanup(self.deps.stop)
        self.identity = p.snapshot(self.source, self.tools, 'main', p.OPTIONS)

    def write_record(self):
        return p.record(self.source, self.tools, self.out, self.identity)

    def test_complete_record_verifies(self):
        self.write_record()
        actual = p.verify(self.out, self.tools, 'main', p.sha256(self.source))
        self.assertEqual(actual['options'], p.OPTIONS)
        self.assertEqual(set(actual['outputs']), set(p.OUTPUTS))

    def test_changed_tool_rejected_before_recording(self):
        (self.tools / 'call_window.py').write_text('changed')
        with self.assertRaisesRegex(ValueError, '重写期间'):
            self.write_record()
        self.assertFalse((self.out / 'main.provenance.json').exists())

    def test_shared_rewriter_dependency_is_bound_to_the_record(self):
        shared = self.root / 'shared-relr.py'
        shared.write_text('original shared helper')
        with patch.object(p, 'SHARED_TOOLS', {'shared/third_party/d2r/relr.py': shared}):
            self.identity = p.snapshot(self.source, self.tools, 'main', p.OPTIONS)
            self.write_record()
            shared.write_text('changed shared helper')
            with self.assertRaisesRegex(ValueError, '工具'):
                p.verify(self.out, self.tools, 'main', p.sha256(self.source))

    def test_changed_input_or_output_is_rejected(self):
        self.write_record()
        with self.assertRaisesRegex(ValueError, '输入凭据'):
            p.verify(self.out, self.tools, 'main', '0' * 64)
        (self.out / 'main.gates.tsv').write_text('changed')
        with self.assertRaisesRegex(ValueError, '产物已改变'):
            p.verify(self.out, self.tools, 'main', p.sha256(self.source))

    def test_non_native_rules_are_rejected(self):
        self.identity['options'] = {'ruleset': 'touch-run-v4', 'private_gates': True}
        self.write_record()
        with self.assertRaisesRegex(ValueError, 'private_gates'):
            p.verify(self.out, self.tools, 'main', p.sha256(self.source))

    def test_dependency_change_is_rejected(self):
        self.write_record()
        with patch.object(p, 'dependencies', return_value={'capstone': 'different'}):
            with self.assertRaisesRegex(ValueError, '依赖已改变'):
                p.verify(self.out, self.tools, 'main', p.sha256(self.source))


if __name__ == '__main__':
    unittest.main()
