"""Breath of the Wild 1.9.0's sun shadow map at 2048 (games/totk/runtime/botw_shadow_res.h) without the game: the
words, TOTK_SHADOW_RES / shadows.txt and the patch on a fake main (tests/test_botw_shadow_res.c)."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ShadowRes(unittest.TestCase):
    def test_shadow_res(self):
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / 'shadow_res'
            build = subprocess.run(
                [compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                 str(ROOT / 'tests/test_botw_shadow_res.c'), '-o', str(executable)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('shadow res ok', run.stdout)

    def test_the_runtime_calls_it_only_on_190(self):
        text = (ROOT / 'games/totk/runtime/game_patches_botw.c').read_text()
        self.assertIn('#include "botw_shadow_res.h"', text)
        start = text.index('void runtime_game_patches(Module *m) {')
        body = text[start:text.index('\n}\n', start)]
        self.assertIn('#ifdef GAME_BOTW190\n    patch_shadow_res(m);\n#endif', body)

    def rows(self):
        """native_heaps as it stands in the source: [k, what the larger map adds to display / GPU / extra, GPU, extra]."""
        compiler = shutil.which('cc')
        if not compiler:
            self.skipTest('A C compiler is required')
        text = (ROOT / 'games/totk/runtime/game_patches_botw.c').read_text()
        start = text.index('static unsigned native_round_up(')
        heaps = text[start:text.index('\n}\n', start) + 3]
        probe = '''#include <math.h>
#include <stdio.h>
#include <string.h>
#include "%s"
static int on; static int shadow_res_on(void) { return on; }
%s
int main(void) {
    const int k[] = {160, 216, 240, 320};
    for (unsigned i = 0; i < sizeof k / sizeof *k; i++) {
        unsigned d0, g0, e0, d1, g1, e1;
        on = 0; native_heaps(k[i], &d0, &g0, &e0);
        on = 1; native_heaps(k[i], &d1, &g1, &e1);
        printf("%%d %%u %%u %%u %%u %%u\\n", k[i], d1 - d0, g1 - g0, e1 - e0, g0, e0);
    }
    return 0;
}
''' % (ROOT / 'games/totk/runtime/botw_shadow_res.h', heaps)
        with tempfile.TemporaryDirectory() as directory:
            source, executable = Path(directory) / 'heaps.c', Path(directory) / 'heaps'
            source.write_text(probe)
            build = subprocess.run([compiler, '-std=c11', '-Wall', '-Werror', '-Wno-unused-function', str(source), '-lm', '-o', str(executable)],
                                   capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            return [list(map(int, line.split())) for line in subprocess.check_output([str(executable)], text=True).splitlines()]

    def test_the_heaps_grow_with_the_larger_map(self):
        """The map and its copy take about 24 MiB more of the graphics system's GPU heap; a heap that is too small ends
        in a null pointer (main+0xed7128)."""
        maps = lambda size: size * size * 2 * 3 + (size // 2) ** 2 * 2 * 3   # three Depth16 layers and the half-size copy
        more = (maps(2048) - maps(896)) / (1 << 20)
        for k, display, gpu, extra, _, _ in self.rows():
            with self.subTest(width=16 * k):
                self.assertEqual(display, 0)
                self.assertGreaterEqual(gpu, more)
                self.assertGreaterEqual(extra, gpu, 'the heaps that hold the GPU heap grow at least as much')

    def test_the_gpu_heap_keeps_the_games_own_ratio(self):
        """115 MiB for a 1600x900 scene as shipped. 192 MiB at 2560x1440 was enough for one save and left 16 to 32 MiB
        (160 crashed, with the larger shadow map 176): five reports, main+0xed7128, until 2026-12-17."""
        for k, _, _, _, gpu, extra in self.rows():
            with self.subTest(width=16 * k):
                self.assertGreaterEqual(gpu, 115 * (16 * k * 9 * k) / (1600 * 900))
                self.assertGreaterEqual(extra - 320, gpu - 192, 'the root and memory heaps grow with it')
        self.assertEqual(self.rows()[0][4:], [304, 624])

    def test_the_setting_is_read_before_the_heaps_are_sized(self):
        text = (ROOT / 'games/totk/runtime/game_patches_botw.c').read_text()
        body = text[text.index('static int shadow_res_on(void) {'):]
        body = body[:body.index('\n}\n')]
        self.assertIn('shadow_res_start(', body)
        self.assertIn('runtime_output_res(NULL, NULL)', body, 'without the larger heaps the larger map stays off')
        self.assertEqual(text.count('shadow_res_start('), 1)


if __name__ == '__main__':
    unittest.main()
