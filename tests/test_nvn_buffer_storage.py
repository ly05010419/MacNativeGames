"""An NVN buffer is made as the game asks, also when it is larger than what its pool has left: the driver compares nothing and
the games never look at the result. The Switch 2 Edition of Breath of the Wild ended in its next GetAddress (reports 1990, 1991)
because only the Switch 1 version was allowed it."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = 'third_party/d2r_gfx/gfx/nvn'
RULE = ROOT / 'shared' / NVN / 'nvn_buffer_storage.inc'
COPIES = [ROOT / 'shared' / NVN / 'hle_nvn.c'] + sorted(p for p in ROOT.glob(f'games/*/{NVN}/hle_nvn.c') if not p.is_symlink())
HARNESS = r'''
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#define MAGIC(a,b,c,d) ((uint32_t)(a)|(uint32_t)(b)<<8|(uint32_t)(c)<<16|(uint32_t)(d)<<24)
#define LOG(...) (printf(__VA_ARGS__), putchar('\n'))
typedef struct { uint32_t magic, flags; uint8_t *mem; uint64_t size; } pool_t;
%s
int main(void) {
    pool_t pool = {MAGIC('P','O','O','L'), 0, 0, 0x195000}, dead = {0, 0, 0, 0x195000};
    printf("%%d%%d%%d%%d%%d%%d%%d", buffer_storage(&pool, 0, 0x195000), buffer_storage(&pool, 0, 0x1b0000), buffer_storage(&pool, 0x195000, 16),
           buffer_storage(&pool, 0x195001, 16), buffer_storage(&pool, -1, 16), buffer_storage(&dead, 0, 16), buffer_storage(0, 0, 16));
    return 0;
}
'''


class BufferStorage(unittest.TestCase):
    def test_a_buffer_larger_than_its_pool_is_made(self):
        compiler = shutil.which('clang')
        if not compiler:
            self.skipTest('clang is required')
        function = re.search(r'^static int buffer_storage\(.*?return 1;\}\n', RULE.read_text(encoding='utf-8'), re.S | re.M).group(0)
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'probe'
            Path(work, 'probe.c').write_text(HARNESS % function, encoding='utf-8')
            subprocess.run([compiler, '-Wall', '-Werror', str(Path(work, 'probe.c')), '-o', str(exe)], check=True)
            said = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.splitlines()
        self.assertEqual(said[-1], '1110000')
        self.assertIn('buffer of 1769472 bytes at offset 0 of a 1658880-byte pool', said[0])
        self.assertEqual(len(said), 3, 'one line for each buffer over its pool')

    def test_every_copy_asks_the_one_function(self):
        """The first fix (December 2026) changed the shared copy only; Breath of the Wild is built from games/totk's own."""
        self.assertIn(ROOT / 'games/totk' / NVN / 'hle_nvn.c', COPIES)
        for copy in COPIES:
            source = copy.read_text(encoding='utf-8')
            with self.subTest(copy=str(copy.relative_to(ROOT))):
                self.assertIn('#include "nvn_buffer_storage.inc"', source)
                self.assertNotIn('int buffer_storage(', source)
                self.assertEqual((copy.parent / 'nvn_buffer_storage.inc').resolve(), RULE)
                bodies = re.findall(r'^NVN\(nvnBufferInitialize, .*?(?=^NVN\(nvnBufferFinalize)', source, re.S | re.M)
                self.assertEqual(len(bodies), source.count('NVN(nvnBufferInitialize,'))
                self.assertTrue(bodies)
                for body in bodies:
                    self.assertEqual(body.count('return 0;'), 1, body[:200])
                    self.assertIn('if(!buffer_storage(v->pool,v->off,v->size))return 0;', body)
                    self.assertNotIn('#if', body, 'the driver is the same one for every game')


if __name__ == '__main__':
    unittest.main()
