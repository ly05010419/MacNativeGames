"""Check the SDK 21 font list with a caller-owned output buffer."""
import pathlib
import subprocess
import sys
import tempfile
import unittest

RUNTIME = pathlib.Path(__file__).resolve().parents[1] / 'games/totk/runtime'
PROBE = r'''
#include "shared_font.c"
#include <assert.h>

_Noreturn void runtime_fail(const char *message) { abort(); }
const char *runtime_game_text(const char *file, const char *key) { abort(); }
const char *runtime_game_sha256(const char *file, const char *key) { abort(); }
uint64_t runtime_game_number(const char *file, const char *key) { abort(); }

static void mock_fonts(void) {
    static uint8_t bytes[SHARED_FONT_COUNT * 16];
    region = bytes;
    for (int i = 0; i < SHARED_FONT_COUNT; ++i) {
        offsets[i] = 16 * i + 8;
        rows[i].font_bytes = 8;
    }
}

int main(void) {
    pthread_once(&once, mock_fonts);
    pl_font_data_t out[SHARED_FONT_COUNT + 1] = {0};
    int count = 0;
    assert(all_fonts(&count, out, 2, 0));
    assert(count == 2 && !out[2].address);
    assert(out[1].type == 1 && out[1].address == region + offsets[1] && out[1].size == 8);
    assert(all_fonts(&count, out, SHARED_FONT_COUNT + 1, 0));
    assert(count == SHARED_FONT_COUNT && !out[count].address);
    assert(!all_fonts(&count, out, 0, 0));
    assert(!all_fonts(&count, out, -1, 0));
    assert(!all_fonts(&count, NULL, 1, 0));
    assert(!all_fonts(NULL, out, 1, 0));
}
'''


@unittest.skipUnless(sys.platform == 'darwin', 'uses macOS host APIs')
class SplatoonFonts(unittest.TestCase):
    def test_shared_font_count(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / 'probe'
            subprocess.run([
                'xcrun', 'clang', '-std=c11', '-DGAME_NS2=1', '-DGAME_SPLR=1',
                '-I' + str(RUNTIME), '-x', 'c', '-', '-o', str(exe),
            ], input=PROBE, text=True, check=True)
            subprocess.run([exe], check=True)
