"""A shader's text is searched as bytes when its library is loaded (nvn_mtl.m msl_has): the same answers as strstr."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MTL = (ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/nvn_mtl.m').read_text(encoding='utf-8')


def function(head):
    start = MTL.index(head)
    return MTL[start:MTL.index('\n}\n', start) + 3]


PROBE = r'''
#import <Foundation/Foundation.h>
#include <string.h>
@FUNCTIONS@
static unsigned g_seed = 1;
static unsigned rnd(unsigned n) { g_seed = g_seed * 1103515245u + 12345u; return (g_seed >> 16) % n; }
int main(void) { @autoreleasepool {
    static const char *pieces[] = {"double ", "doubl", "ouble ", "b", "bb", " ", "[[depth(", "[[dept", "h(", "[[", "unsupported_GLSLstd450", "unsupported_", "G", "GLSL",
                                   ".read(", ";\n", "float4 v = "};
    static const struct { const char *word; size_t rare; } words[] = {{"double ", 3}, {"unsupported_GLSLstd450", 12}, {"[[depth(", 6}};
    unsigned found[3] = {0};
    for (int round = 0; round < 40000; round++) { @autoreleasepool {
        char text[512]; size_t n = 0; text[0] = 0;
        for (unsigned k = rnd(14); k-- > 0;) { const char *p = pieces[rnd(sizeof pieces / sizeof *pieces)]; size_t l = strlen(p); if (n + l >= sizeof text) break; memcpy(text + n, p, l + 1); n += l; }
        for (int w = 0; w < 3; w++) {
            const int want = strstr(text, words[w].word) != NULL;
            if (msl_has(text, n, words[w].word, words[w].rare) != want) { printf("msl_has %s in <%s>: not %d\n", words[w].word, text, want); return 1; }
            found[w] += (unsigned)want;
        }
    } }
    if (msl_has(NULL, 0, "double ", 3) || msl_has("doubl", 5, "double ", 3)) { printf("a text shorter than the word\n"); return 1; }
    char bytes[32]; memset(bytes, 'x', sizeof bytes); memcpy(bytes + 8, "double ", 7);   // no NUL behind the text: only its length ends the search
    if (msl_has(bytes, 14, "double ", 3) || !msl_has(bytes, 15, "double ", 3)) { printf("a word that crosses the end of the text\n"); return 1; }
    if (found[0] < 1000 || found[1] < 1000 || found[2] < 1000) { printf("the texts test too little: %u %u %u\n", found[0], found[1], found[2]); return 1; }
    printf("pass: the same answers in 40000 texts\n");
    return 0;
} }
'''


@unittest.skipUnless(sys.platform == 'darwin', 'Objective-C with Foundation')
class MslByteSearch(unittest.TestCase):
    def test_same_answers_as_a_search_of_the_whole_text(self):
        source = PROBE.replace('@FUNCTIONS@', function('static int msl_has('))
        with tempfile.TemporaryDirectory() as directory:
            path, probe = Path(directory) / 'probe.m', Path(directory) / 'probe'
            path.write_text(source, encoding='utf-8')
            build = subprocess.run([shutil.which('clang') or 'clang', '-O1', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                                    str(path), '-framework', 'Foundation', '-o', str(probe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(probe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('pass: the same answers', run.stdout)


if __name__ == '__main__':
    unittest.main()
