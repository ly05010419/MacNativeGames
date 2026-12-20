"""Check the camera patch against a sparse set of v65536 instruction signatures."""
from pathlib import Path
import subprocess
import tempfile
import unittest

RUNTIME = Path(__file__).resolve().parents[1] / 'games/totk/runtime'


class SplrAim(unittest.TestCase):
    def test_stick_only_and_no_partial_patch(self):
        source = r'''
#include <assert.h>
#include <stdlib.h>
#include "splr_aim.h"

static unsigned destination(unsigned pc, uint32_t branch) {
    assert(branch >> 26 == 5);  /* B imm26 */
    return pc + ((int32_t)(branch << 6) >> 4);
}

int main(void) {
    enum { start = 0x245fa84, end = 0x2460a4c, ro = end + 512 };
    const uintptr_t flag = 0x123456789abcULL;
    uint8_t *text = calloc(1, ro);
    assert(text);
    uint32_t *words = (uint32_t *)text;
    const struct { unsigned pc, word; } signature[] = {
        {0x245fa84,0x3956e708}, {0x245fa8c,0x54000a81}, {0x245fbdc,0x1e214161},
        {0x245fd48,0x1e211c01}, {0x245fd4c,0x1e2121a0}, {0x245fd50,0x54000104},
        {0x245fd5c,0x3950810a}, {0x245fd6c,0x3700012a}, {0x245fd78,0xb90077ff},
        {0x245fd94,0x1e204160}, {0x2460930,0x7100011f}, {0x2460950,0x1e241c00},
        {0x2460974,0x1e211c81}, {0x2460a48,0x340001a8},
    };
    size_t n = sizeof signature / sizeof *signature;
    for (size_t i = 0; i < n; ++i) words[signature[i].pc/4] = signature[i].word;
    uint32_t expected[(ro - start) / 4];
    memcpy(expected, text + start, sizeof expected);
    assert(!splr_hybrid_aim(text, end - 1, ro, flag));
    assert(!splr_hybrid_aim(text, end, end + 256, flag));
    text[ro - 80] = 1;
    assert(!splr_hybrid_aim(text, end, ro, flag));
    text[ro - 80] = 0;
    assert(!memcmp(expected, text + start, sizeof expected));
    for (size_t i = 0; i < n; ++i) {
        words[signature[i].pc/4] ^= 1;
        assert(!splr_hybrid_aim(text, end, ro, flag));
        words[signature[i].pc/4] ^= 1;
        assert(!memcmp(expected, text + start, sizeof expected));
    }
    assert(splr_hybrid_aim(text, end, ro, flag));
    const unsigned site[] = {0x245fa8c, 0x245fd48, 0x245fd6c, 0x2460930};
    const unsigned target[] = {0x245fbdc, 0x245fd4c, 0x245fd90, 0x2460934};
    const unsigned original[] = {0x54000081, 0x1e211c01, 0x3700008a, 0x7100011f};
    for (unsigned i = 0; i < 4; ++i) {
        unsigned offset = ((end+15)&~15) + SPLR_AIM_OFFSET + i*48;
        uint32_t *code = words + offset/4;
        uint32_t jump = 0x14000000 | ((offset - site[i])/4);
        assert(words[site[i]/4] == jump);
        expected[(site[i]-start)/4] = jump;
        assert(code[5] == original[i]);
        assert(code[8] == (i == 3 ? 0x6b1f03ff : 0xd503201f));
        assert(destination(offset + 24, code[6]) == site[i] + 4);
        assert(destination(offset + 36, code[9]) == target[i]);
        assert(!memcmp(code + 10, &flag, 8));
    }
    assert(!memcmp(expected, text + start, end - start));
    free(text);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'aim'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I', str(RUNTIME),
                            '-x', 'c', '-', '-o', str(exe)], input=source, text=True, check=True)
            subprocess.run([str(exe)], check=True, timeout=10)
