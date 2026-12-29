"""A translator fix that reaches few shaders translates only those again (games/oot/scripts/prepare_ns2_seed.py
carry_translations). Ocarina of Time's cache folder is named by its translator's code, so the fix for the cyan eyes
(issue #2718: 393 of 42,848 shaders) had every player translate all of them again; the earlier translations are now
linked into the new folder, except those of the shaders with an instruction the fix translates in another way."""
import contextlib
import importlib.util
import json
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / 'games/oot/scripts'
NAMES = ('prepare_shader_seed', 'prepare_ns2_seed', 'ns2_shader_corpus', 'shader_list')


@contextlib.contextmanager
def oot_scripts():
    """Ocarina of Time's scripts, whatever another test module imported under the same names before."""
    other, path = {n: sys.modules.pop(n) for n in NAMES if n in sys.modules}, list(sys.path)
    sys.path.insert(0, str(SCRIPTS))
    try:
        yield
    finally:
        for n in NAMES:
            sys.modules.pop(n, None)
        sys.modules.update(other)
        sys.path[:] = path


def load_seed():
    with oot_scripts():
        spec = importlib.util.spec_from_file_location('oot_seed_carry', SCRIPTS / 'prepare_ns2_seed.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    return module


NOP = (0x918, 0)
VOTEU_UP0 = (0x886, 0 << 17)      # writes UP0
VOTEU_NONE = (0x886, 7 << 17)     # writes no predicate


class Carry(unittest.TestCase):
    def setUp(self):
        self.seed = load_seed()
        self.tmp = tempfile.TemporaryDirectory()
        base = Path(self.tmp.name)
        self.root, self.corpus = base / 'ns2-seed-cache/oot', base / 'oot.bin'
        self.root.mkdir(parents=True)
        self.before, self.after = base / 'before', base / 'after'
        self.before.write_bytes(b'the translator before'); self.after.write_bytes(b'the translator after')
        self.carries = ((self.seed.code_sha256(self.before), self.seed.code_sha256(self.after), self.seed.writes_uniform_vote),)
        shaders = {'plain': [NOP, NOP], 'reached': [NOP, VOTEU_UP0], 'no-predicate': [VOTEU_NONE, NOP]}
        self.keys, records = {}, []
        for name, words in shaders.items():
            control, code = name.encode().ljust(0x60, b'\0'), b''.join(struct.pack('<QQ', *w) for w in words)
            self.keys[name] = self.seed.shader_key(control, code)
            records.append(struct.pack('<IIIH', 1, len(control), len(code), len(name)) + name.encode() + control + code)
        self.corpus.write_bytes(self.seed.CORPUS_MAGIC + struct.pack('<I', len(records)) + b''.join(records))
        self.keys['elsewhere'] = 'e' * 64   # cached, but not in the corpus: nothing says what its code holds
        self.old = self.cache_of(self.before, self.seed.translation_context)

    def tearDown(self):
        self.tmp.cleanup()

    def cache_of(self, translator, context, depth='minus-w'):
        folder = self.root / context(translator, depth)
        (folder / 'tool/build/shader-service').mkdir(parents=True)
        shutil.copy2(translator, folder / 'tool/build/shader-service/totk_xlate')
        (folder / 'verified.txt').write_text('of the old run')
        for key in self.keys.values():
            for end in ('.variants', '-' + 'a' * 12 + '_b.metal', '-' + 'a' * 12 + '_b.json'):
                (folder / (key + end)).write_text(key + end)
        return folder

    def carry(self, depth='minus-w', carries=None):
        return self.seed.carry_translations(self.root, self.after, depth, self.corpus, self.carries if carries is None else carries)

    def new(self):
        return self.root / self.seed.translation_context(self.after, 'minus-w')

    def test_only_what_the_change_reaches_is_left_out(self):
        self.assertEqual(self.carry(), (self.old, 2, 2))
        self.assertEqual({p.name[:64] for p in self.new().iterdir()}, {self.keys['plain'], self.keys['no-predicate']})
        self.assertEqual(len(list(self.new().iterdir())), 6)   # neither the old program nor its run's list
        name = self.keys['plain'] + '.variants'
        self.assertEqual((self.new() / name).stat().st_ino, (self.old / name).stat().st_ino)   # linked: no space, digests kept
        self.assertTrue((self.old / (self.keys['reached'] + '.variants')).is_file())           # the old folder as it was

    def test_a_folder_there_already_is_left_alone(self):
        self.new().mkdir()
        self.assertIsNone(self.carry())
        self.assertEqual(list(self.new().iterdir()), [])

    def test_an_interrupted_carry_starts_over(self):
        partial = self.new().with_name(self.new().name + '.partial')
        partial.mkdir(); (partial / (self.keys['reached'] + '.variants')).write_text('half')
        self.assertEqual(self.carry()[1:], (2, 2))
        self.assertFalse((self.new() / (self.keys['reached'] + '.variants')).exists())
        self.assertFalse(partial.exists())

    def test_another_translator_or_depth_mode_carries_nothing(self):
        self.assertIsNone(self.carry(carries=()))
        self.assertIsNone(self.carry(carries=(('0' * 64, self.carries[0][1], self.carries[0][2]),)))
        self.assertIsNone(self.carry(depth='zero'))
        self.assertEqual([p.name for p in self.root.iterdir()], [self.old.name])

    def test_a_folder_named_the_old_way_is_carried_too(self):
        shutil.rmtree(self.old)
        legacy = self.cache_of(self.before, self.seed.legacy_translation_context)
        self.assertEqual(self.carry(), (legacy, 2, 2))

    def test_a_damaged_corpus_carries_nothing(self):
        self.corpus.write_bytes(self.corpus.read_bytes()[:-8])
        with self.assertRaises(ValueError):
            self.carry()
        self.assertFalse(self.new().exists())


class CarriesAreRecorded(unittest.TestCase):
    def test_each_carry_is_two_translators_of_the_ledger_in_a_row(self):
        history = [c['code_sha256'] for c in json.loads((ROOT / 'tools/translator_changes.json').read_text())
                   ['translators']['games/oot/prebuilt/macos-arm64/totk_xlate']['history']]
        for before, after, affects in load_seed().TRANSLATOR_CARRIES:
            self.assertIn((before, after), list(zip(history, history[1:])))
            self.assertTrue(callable(affects))


if __name__ == '__main__':
    unittest.main()
