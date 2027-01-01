"""Ocarina of Time's step near a whole number of 1/60 s is that number (games/oot/runtime/oot_whole_steps.h).

The runtime gives the game each frame's measured length; main cuts the ratio to whole numbers and adds those to counters
(the ocarina's playback, the Scarecrow's Song, a pickup's count-up), and 0.9999 adds 0. The two step veneers and the
routine they jump to run here as they are written into the game, on synthetic frame lengths."""
import platform
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

RUNTIME = Path(__file__).resolve().parents[1] / 'runtime'

HOST = r'''
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
extern unsigned char step_state[4096];
extern float call_input(void *fw, float s0, float s1), call_logic(void *fw, float s0, float s1);
extern uint64_t step_flags[8];
static unsigned char fw[0x400] __attribute__((aligned(16)));
static int bad;
#define CHECK(x, ...) do { if (!(x)) { bad++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static float step(int logic, double ms, float numerator) {
    const uint64_t ticks = (uint64_t)(ms * 31250.0 + 0.5);
    memcpy(fw + 0x100, &ticks, 8);
    const float r = logic ? call_logic(fw, 60, numerator) : call_input(fw, 60, numerator);
    CHECK(step_flags[0] == 0x60000000 && step_flags[1] == 0x5a5a5a5a5a5a5a5aull && step_flags[2] == 0xa5a5a5a5a5a5a5a5ull && step_flags[3] == 0x1234 && step_flags[4] == 0x5678 && step_flags[5] == step_flags[1] && step_flags[6] == step_flags[2], "a register or the flags changed");
    return r;
}
/* frames lying on a grid of `period` ms, each up to `jitter` ms off it: the lengths differ, their sum does not drift */
static void run(int logic, double period, double jitter, float numerator, int frames, double *sum, double *real, float *least, float *most) {
    double last = 0; unsigned seed = 11; *sum = *real = 0; *least = 1e9f; *most = 0;
    for (int i = 1; i <= frames; i++) {
        seed = seed * 1103515245u + 12345u;
        const double now = i * period + jitter * (((seed >> 16) % 2001) / 1000.0 - 1), ms = now - last; last = now;
        const float r = step(logic, ms, numerator);
        *sum += r; *real += ms * 60 / 1000; if (r < *least) *least = r; if (r > *most) *most = r;
    }
}
int main(void) {
    double sum, real; float least, most;
    for (int logic = 0; logic < 2; logic++) {
        memset(step_state, 0, sizeof step_state);
        run(logic, 1000 / 60.0, 0.9, 60, 600, &sum, &real, &least, &most);
        CHECK(least == 1 && most == 1, "60 fps: steps of %.7f to %.7f", least, most);
        CHECK(fabs(sum - real) < 0.2, "60 fps: %.3f steps in %.3f sixtieths", sum, real);
        run(logic, 1000 / 30.0, 0.9, 60, 300, &sum, &real, &least, &most);
        CHECK(least == 2 && most == 2, "30 fps: steps of %.7f to %.7f", least, most);
        run(logic, 1000 / 60.0, 0.9, 30, 300, &sum, &real, &least, &most);
        CHECK(least == 0.5f && most == 0.5f, "the 30 selector: steps of %.7f to %.7f", least, most);
        for (double fps = 41; fps < 75; fps += 1.5) {   /* no frame rate runs the game fast or slow, none stops a counter below 60 */
            run(logic, 1000 / fps, 0.4, 60, 900, &sum, &real, &least, &most);
            CHECK(fabs(sum - real) < 0.3, "%.1f fps: %.3f steps in %.3f sixtieths", fps, sum, real);
            CHECK(least > 0, "%.1f fps: a step of %.4f", fps, least);
            if (fps < 58) CHECK(least >= 1, "%.1f fps: a step of %.4f below one", fps, least);
        }
        CHECK(fabsf(step(logic, 8.3333, 60) - 0.5f) < 0.13f, "120 fps: a short frame stays short");
        for (int i = 0; i < 4; i++) step(logic, 8.3333, 60);
        CHECK(fabsf(step(logic, 8.3333, 60) - 0.5f) < 1e-3f, "120 fps: half a step");
        CHECK(step(logic, 2300, 60) == 2, "a hitch of 2.3 s is two steps at most");
        for (int i = 0; i < 40; i++) CHECK(step(logic, i % 2 ? 0.4 : 18.5, 60) > 0, "a very short frame after a long one still moves");
        sum = real = 0;   /* a very short frame gives less than is due: the rest is not lost */
        for (int i = 0; i < 3000; i++) { const double ms = (const double[]){16, 1, 33}[i % 3]; sum += step(logic, ms, 60); real += ms * 60 / 1000; }
        CHECK(fabs(sum - real) < 0.3, "16, 1 and 33 ms in turn: %.3f steps in %.3f sixtieths", sum, real);
        const float pin = 0.75f / 60; memcpy(step_state, &pin, 4);
        CHECK(fabsf(step(logic, 16.6, 60) - 0.75f) < 1e-5f, "a pinned step stays what it was pinned to");
        memset(step_state, 0, 4);
    }
    if (!bad) puts("ok");
    return bad != 0;
}
'''


def words(name, text):
    return [int(x, 16) for x in re.findall(r'0x[0-9a-f]{6,8}\b', re.search(name + r'\[[A-Z_]*\] = \{(.*?)\n\s*\};', text, re.S)[1])]


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64', 'runs the veneers themselves')
class WholeSteps(unittest.TestCase):
    def program(self, folder, change=None):
        step, whole = (RUNTIME / 'oot_timestep.h').read_text(), (RUNTIME / 'oot_whole_steps.h').read_text()
        at, back = (int(re.search(rf'{n} = (\d+)', whole)[1]) for n in ('OOT_WHOLE_AT', 'OOT_WHOLE_BACK'))
        cells = [int(n) for n in re.search(r'oot_whole_cell_words\[4\] = \{(.*?)\}', whole)[1].split(',')]
        code = words('oot_whole_words', whole)
        self.assertEqual(len(code), int(re.search(r'OOT_WHOLE_WORDS = (\d+)', whole)[1]))
        if change:
            change(code)
        asm = '.data\n.p2align 12\n.globl _step_state\n_step_state: .space 4096\n.globl _step_flags\n.p2align 4\n_step_flags: .space 64\n.text\n.p2align 2\n'
        for logic, (name, ret) in enumerate((('input', 21), ('logic', 30))):
            veneer = words(name, step)
            self.assertEqual(veneer[at], code[0], 'the word that the routine replaces')
            own = list(code)
            if logic:
                for i in cells:
                    own[i] += 1 << 10
            asm += (f'.globl _call_{name}\n_call_{name}:\n stp x29, x30, [sp, #-64]!\n stp x19, x21, [sp, #16]\n stp d8, d9, [sp, #32]\n mov x19, x0\n mov x21, x0\n'
                    ' mov x16, #0x1234\n mov x17, #0x5678\n movi v18.16b, #0x5a\n movi v19.16b, #0xa5\n cmp xzr, xzr\n'
                    f' bl L_{name}\n mrs x10, NZCV\n adrp x9, _step_flags@PAGE\n add x9, x9, _step_flags@PAGEOFF\n str x10, [x9]\n str d18, [x9, #8]\n str d19, [x9, #16]\n stp x16, x17, [x9, #24]\n mov x11, v18.d[1]\n mov x12, v19.d[1]\n stp x11, x12, [x9, #40]\n'
                    + (' fmov s0, s8\n' if logic else '') + ' ldp d8, d9, [sp, #32]\n ldp x19, x21, [sp, #16]\n ldp x29, x30, [sp], #64\n ret\n')
            asm += f'L_{name}:\n'
            for i, w in enumerate(veneer):
                asm += {2: ' adrp x17, _step_state@PAGE\n', 3: ' add x17, x17, _step_state@PAGEOFF\n', at: f' b L_{name}_whole\nL_{name}_back:\n', ret: ' ret\n'}.get(i, f' .long 0x{w:08x}\n')
            asm += f'L_{name}_whole:\n' + ''.join(f' b L_{name}_back\n' if i == back else f' .long 0x{w:08x}\n' for i, w in enumerate(own))
        folder = Path(folder)
        (folder / 'step.S').write_text(asm)
        (folder / 'host.c').write_text(HOST)
        subprocess.run(['cc', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', str(folder / 'host.c'), str(folder / 'step.S'), '-o', str(folder / 'step')], check=True)
        return subprocess.run([str(folder / 'step')], capture_output=True, text=True)

    def test_a_steady_frame_rate_gives_whole_steps_and_the_clock_stays_right(self):
        with tempfile.TemporaryDirectory() as folder:
            r = self.program(folder)
        self.assertEqual((r.returncode, r.stdout), (0, 'ok\n'))

    def test_the_checks_see_a_missing_rule_and_a_lost_remainder(self):
        def no_rule(code):
            code[26] = 0xbf800000   # a tolerance below 0: every length as measured
        def no_remainder(code):
            code[2] = 0x1e2703f1   # fmov s17, wzr in place of the load
        def no_debt(code):
            code[20] = 0x1e313a12   # fsub s18, s16, s17: what is left of the time given, not of the time due
        for change, seen in ((no_rule, '60 fps: steps of'), (no_remainder, 'sixtieths'), (no_debt, '16, 1 and 33 ms in turn')):
            with tempfile.TemporaryDirectory() as folder:
                r = self.program(folder, change)
            self.assertEqual(r.returncode, 1)
            self.assertIn(seen, r.stdout)

    def test_the_patch_runs_after_the_veneers(self):
        source = (RUNTIME / 'game_patches_ns2.c').read_text()
        self.assertLess(source.index(' patch_oot_timestep(m);'), source.index(' patch_oot_whole_steps(m);'))


if __name__ == '__main__':
    unittest.main()
