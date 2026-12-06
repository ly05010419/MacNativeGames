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


class CarriedRecords(unittest.TestCase):
    """Every player's rewrite of a version's main is the same image (expected-*.json rewritten_sha256), so the repository
    carries each version's record (games/<totk|botw>/assets/rewritten-words/<version>.bin: offsets and that image's
    SHA-256, no game code). An app whose work folder lost the retail main gets it (user 2026-12-06: "如果用户删除了 原版main
    也没事"): the Launcher's Breath of the Wild, its work folder made again from the app, had no record after an update."""

    VERSIONS = ('v0', 'v121', 'v143', 'botw160', 'botw190')   # the games with the 金手指 page: Tears of the Kingdom, Breath of the Wild

    def setUp(self):
        import build_app
        self.build_app = build_app
        self.dir = Path(tempfile.mkdtemp())

    def test_every_version_carries_the_record_of_its_rewrite(self):
        for version in self.VERSIONS:
            with self.subTest(version=version):
                path = self.build_app.carried_rewritten_words(version)
                digest, words = rewritten_words.decode(path.read_bytes())
                # a rewriter that changes the image changes expected-*.json too: then make the record again (rewritten_words.py)
                self.assertEqual(digest, self.build_app.VERSIONS[version]['rewritten_sha256']['main.patched.bin'])
                self.assertGreater(len(words), 1000)
                self.assertEqual(words, sorted(set(words)))
                self.assertTrue(all(w % 4 == 0 for w in words))

    def app(self, image=b'the rewritten main'):
        res = self.dir/'res'
        patched = res/'rewritten/botw190/main.patched.bin'
        patched.parent.mkdir(parents=True)
        patched.write_bytes(image)
        return res, res/'extracted/botw190/exefs/main.rewritten-words'

    def carried(self, digest):
        path = self.dir/'botw190.bin'
        path.write_bytes(rewritten_words.encode(digest, [8, 12, 64]))
        return path

    def write(self, res, retail, carried):
        from unittest import mock
        with mock.patch.object(self.build_app, 'carried_rewritten_words', return_value=carried), \
             mock.patch.object(self.build_app, 'say'):
            self.build_app.write_rewritten_words(retail, res, 'botw190', 'botw')

    def test_no_retail_main_the_carried_record(self):
        res, out = self.app()
        carried = self.carried(hashlib.sha256(b'the rewritten main').hexdigest())
        self.write(res, self.dir/'deleted/main', carried)
        self.assertEqual(out.read_bytes(), carried.read_bytes())

    def test_another_rewrite_no_record(self):   # an ExeFS mod's main: its words are not the carried ones
        res, out = self.app()
        self.write(res, self.dir/'deleted/main', self.carried(hashlib.sha256(b'another image').hexdigest()))
        self.assertFalse(out.exists())

    def test_the_retail_main_comes_first(self):
        retail = self.dir/'main'
        retail.write_bytes(nso_bytes(digests=False))
        image = bytearray(image_of(retail.read_bytes())) + bytes(0x100)
        struct.pack_into('<I', image, 0x10, 0x14000040)
        res, out = self.app(bytes(image))
        self.write(res, retail, self.carried(hashlib.sha256(bytes(image)).hexdigest()))
        self.assertEqual(rewritten_words.decode(out.read_bytes())[1], [0x10])


if __name__ == '__main__':
    unittest.main()
