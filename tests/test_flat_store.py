"""flat_note / flat_store in hle_nvn.c: fast deduplication and inline typed sort must be
bit-exact against the reference libc qsort path across empty, single, pre-sorted,
reverse-sorted, heavily duplicated, adversarial, and random uniform range lists."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HLE = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/hle_nvn.c'
PROBE = ROOT / 'tests/flat_store_probe.c'


def extract_flat_sort(text: str) -> str:
    start = text.index('/* flat_sort_begin */')
    end = text.index('/* flat_sort_end */') + len('/* flat_sort_end */')
    return text[start:end]


@unittest.skipUnless(sys.platform == 'darwin', 'uses macOS clock_gettime_nsec_np and xcrun clang')
class FlatStoreFastSort(unittest.TestCase):
    def test_bit_exact_equivalence_and_negative_controls(self):
        snippet = extract_flat_sort(HLE.read_text())
        self.assertIn('TOTK_FLAT_SORT_FAST', snippet)
        self.assertIn('flat_rng_introsort', snippet)
        self.assertIn('flat_ht_activate', snippet)

        # Negative control 1: drop max-offset update on duplicate in hash table path
        bad_off = snippet.replace(
            'if (off > s->rng[idx].off) s->rng[idx].off = off;',
            '/* negative control: keep first off */',
            1,
        )
        self.assertNotEqual(snippet, bad_off, 'negative control must alter offset update')

        # Negative control 2: drop secondary (hi) tie-breaker in comparator
        bad_cmp = snippet.replace(
            'return a->lo < b->lo || (a->lo == b->lo && (uint64_t)(a->lo + a->size) < (uint64_t)(b->lo + b->size));',
            'return a->lo < b->lo;',
            1,
        )
        self.assertNotEqual(snippet, bad_cmp, 'negative control must alter tie-breaker')

        with tempfile.TemporaryDirectory() as td:
            work = Path(td)
            for name, code, expect_ok in [
                ('fixed', snippet, True),
                ('bad-offset', bad_off, False),
                ('bad-tiebreak', bad_cmp, False),
            ]:
                inc = work / f'{name}.inc'
                exe = work / name
                inc.write_text(code)
                subprocess.run([
                    'xcrun', 'clang', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    f'-DFLAT_SORT_INC="{inc}"', str(PROBE), '-o', str(exe),
                ], check=True)
                for mode in ('1', '2', '0') if expect_ok else ('1',):
                    env = {'TOTK_FLAT_SORT_FAST': mode}
                    r = subprocess.run([str(exe)], env=env, capture_output=True, text=True)
                    if expect_ok:
                        self.assertEqual(r.returncode, 0, f'{name} mode={mode}: {r.stdout}{r.stderr}')
                        self.assertGreaterEqual(r.stdout.count('ok: '), 16, r.stdout)
                    else:
                        self.assertNotEqual(r.returncode, 0, f'{name} unexpectedly passed: {r.stdout}')

    def test_microbenchmark_runs_cleanly(self):
        snippet = extract_flat_sort(HLE.read_text())
        with tempfile.TemporaryDirectory() as td:
            work = Path(td)
            inc = work / 'flat.inc'
            exe = work / 'bench'
            inc.write_text(snippet)
            subprocess.run([
                'xcrun', 'clang', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                f'-DFLAT_SORT_INC="{inc}"', str(PROBE), '-o', str(exe),
            ], check=True)
            r = subprocess.run([str(exe), '--bench'], capture_output=True, text=True, check=True)
            self.assertIn('bench: totk_ring_globals_1500', r.stdout)
            print('\n' + r.stdout.strip())


if __name__ == '__main__':
    unittest.main()
