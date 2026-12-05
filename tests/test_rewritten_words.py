"""scripts/rewritten_words.py: the cheats' record of the words of main the app changed (runtime/cheats.c reads it), on a
synthetic NSO module (no game data); and the build and the express update both write it for Tears of the Kingdom."""
import hashlib
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'games/totk/scripts'))
sys.path.insert(0, str(ROOT/'tests'))
import rewritten_words              # noqa: E402
from test_mod_exefs import DATA_ADDRESS, image_of, nso_bytes   # noqa: E402


class RewrittenWords(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.retail = self.dir/'main'
        self.retail.write_bytes(nso_bytes(digests=False))
        self.image = bytearray(image_of(self.retail.read_bytes()))

    def record(self, patched):
        path = self.dir/'main.patched.bin'
        path.write_bytes(bytes(patched))
        count = rewritten_words.write(self.retail, path, self.dir/'out/main.rewritten-words')
        digest, words = rewritten_words.decode((self.dir/'out/main.rewritten-words').read_bytes())
        self.assertEqual(digest, hashlib.sha256(bytes(patched)).hexdigest())   # bound to the image the loader checks
        self.assertEqual(count, len(words))
        return words

    def test_unchanged_image_lists_nothing(self):
        self.assertEqual(self.record(self.image + bytes(0x100)), [])   # the patch area after the image is not listed

    def test_lists_every_changed_word_below_the_data(self):
        patched = self.image + bytes(0x100)
        struct.pack_into('<I', patched, 0x10, 0x14000040)     # a branch in the code
        patched[0x101] ^= 0xff                                  # one byte of a word
        struct.pack_into('<I', patched, 0x2004, 0xdeadbeef)    # the read-only data
        struct.pack_into('<I', patched, 0x1000, 0x12345678)    # the padding between code and read-only data
        struct.pack_into('<I', patched, DATA_ADDRESS + 8, 1)   # the data: cheats write there freely, not listed
        self.assertEqual(self.record(patched), [0x10, 0x100, 0x1000, 0x2004])

    def test_refuses_what_is_not_a_record(self):
        for data in (b'', b'MNGWORD0' + bytes(68), rewritten_words.encode('0' * 64, [4, 8])[:-1]):
            with self.assertRaises(ValueError):
                rewritten_words.decode(data)

    def test_a_short_image_is_an_error(self):
        with self.assertRaises(ValueError):
            self.record(self.image[:0x100])


class WrittenByTheBuild(unittest.TestCase):
    """The build (step_app) and the express update (update_runtime.py) both write it: an app updated without it would
    let no cheat change main's code."""

    def test_build_and_update_write_it(self):
        build = (ROOT/'build_app.py').read_text()
        update = (ROOT/'update_runtime.py').read_text()
        self.assertIn("write_rewritten_words(tree / f'extracted/{version}/exefs/main', res, version, game)", build)
        self.assertIn("build_app.write_rewritten_words(retail_main, new_res, version, game)", update)

    def test_the_runtime_reads_the_same_format(self):
        cheats = (ROOT/'games/totk/runtime/cheats.c').read_text()
        self.assertIn(f'#define WORDS_MAGIC "{rewritten_words.MAGIC.decode()}"', cheats)
        self.assertIn('main.rewritten-words', cheats)


if __name__ == '__main__':
    unittest.main()
