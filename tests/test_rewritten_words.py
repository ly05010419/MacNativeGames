"""scripts/rewritten_words.py: the cheats' record of the words of main the app changed (runtime/cheats.c reads it), on a
synthetic NSO module (no game data); and the build and the express update both write it for Tears of the Kingdom."""
import hashlib
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'games/totk/scripts'))
sys.path.insert(0, str(ROOT/'tests'))
import rewritten_words              # noqa: E402
from test_mod_exefs import DATA_ADDRESS, image_of, lz4, nso_bytes   # noqa: E402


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
        self.assertIn("write_rewritten_words(tree / f'extracted/{version}/exefs/main', res, version, game, "
                      "tree / '.venv/bin/python', logs)", build)
        self.assertIn("build_app.write_rewritten_words(retail_main, new_res, version, game, tree / '.venv/bin/python', "
                      "logs)", update)


@unittest.skipUnless(lz4, 'the lz4 module (games/totk/requirements.txt) is needed to make a compressed module')
class WithTheLaunchersPython(unittest.TestCase):
    """MNG Launcher runs build_app.py and update_runtime.py with its own Python, which has only the standard library
    (Resources/python: cffi, cryptography, pip, pycparser); the packages of requirements.txt are in the work folder's
    environment. Reading the retail main (LZ4-compressed segments) in the build's own process stopped every express
    update and build of Tears of the Kingdom and Breath of the Wild on Launcher 1.2.2 and 1.2.3 (#2516: "No module named
    'lz4'"). `python -S` is that Python here: no site-packages."""

    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        self.retail = self.dir/'work/totk/extracted/v143/exefs/main'
        self.retail.parent.mkdir(parents=True)
        self.retail.write_bytes(nso_bytes(compress=True, digests=False))
        self.res = self.dir/'app/Contents/Resources/totk'
        patched = bytearray(image_of(nso_bytes(digests=False))) + bytes(0x100)
        struct.pack_into('<I', patched, 0x10, 0x14000040)
        (self.res/'rewritten/v143').mkdir(parents=True)
        (self.res/'rewritten/v143/main.patched.bin').write_bytes(bytes(patched))
        self.out = self.res/'extracted/v143/exefs/main.rewritten-words'

    def only_the_standard_library(self, code):
        return subprocess.run([sys.executable, '-S', '-c', f'import sys; sys.path[:0] = [{str(ROOT)!r}, '
                               f'{str(ROOT/"games/totk/scripts")!r}]\n' + code],
                              capture_output=True, text=True, cwd=self.dir)

    def test_this_python_is_the_launchers(self):
        """The reverse check: reading the compressed main in the process fails here as it did in the Launcher."""
        p = self.only_the_standard_library(f'import rewritten_words; rewritten_words.write({str(self.retail)!r}, '
                                           f'{str(self.res/"rewritten/v143/main.patched.bin")!r}, {str(self.out)!r})')
        self.assertNotEqual(p.returncode, 0)
        self.assertIn('lz4 Python module is missing', p.stderr)

    def test_the_build_writes_the_record(self):
        p = self.only_the_standard_library(
            f'import build_app; from pathlib import Path\n'
            f'build_app.write_rewritten_words(Path({str(self.retail)!r}), Path({str(self.res)!r}), "v143", "totk", '
            f'{sys.executable!r}, Path({str(self.dir/"logs")!r}))')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual(rewritten_words.decode(self.out.read_bytes())[1], [0x10])
        self.assertIn('cheats: 1 words of main are the app', p.stdout)

    def test_the_runtime_reads_the_same_format(self):
        cheats = (ROOT/'games/totk/runtime/cheats.c').read_text()
        self.assertIn(f'#define WORDS_MAGIC "{rewritten_words.MAGIC.decode()}"', cheats)
        self.assertIn('main.rewritten-words', cheats)


class CarriedRecords(unittest.TestCase):
    """Every player's rewrite of a version's main is the same image (expected-*.json rewritten_sha256), so the repository
    carries each version's record (games/<totk|botw>/assets/rewritten-words/<version>.bin: offsets and that image's
    SHA-256, no game code). An app whose work folder lost the retail main gets it (user 2026-12-06: "如果用户删除了 原版main
    也没事"): the Launcher's Breath of the Wild, its work folder made again from the app, had no record after an update."""

    VERSIONS = ('v0', 'v121', 'v143', 'botw160', 'botw190', 'tk2')   # the games with the 金手指 page: Tears of the Kingdom (the NS2
    # Edition too, games/totk2/assets), Breath of the Wild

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
            self.build_app.write_rewritten_words(retail, res, 'botw190', 'botw', sys.executable, self.dir/'logs')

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
