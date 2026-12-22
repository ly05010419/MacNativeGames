"""The physics world gets at least one solver step a frame (shared/runtime/physics_steps.h): Tears of the Kingdom 1.0.0,
1.2.1, 1.4.3 and the Switch 2 Edition, and Ocarina of Time.

The game gives its physics trunc(count * ratio + 0.001) solver steps a frame. With the measured frame step that is 0 for a
frame under 4.16 ms (Ocarina of Time: 2.08 ms), which presents close together after a hitch give; the solver's tables of
contacts then keep the last step's heads, and the next step follows them into memory that was given back. 18 of the 22
players' crash reports in the solver that hold the step before show it with 0 steps (2026-12-21).

tests/test_physics_steps.c holds each program's own words at both places that count the steps, applies the real patch to
them and runs them on this Mac's processor for frames of 1 to 70 ms: as shipped they do give 0 (so the test sees the
fault), patched they never do and give the same number everywhere else. No game file is needed."""
import concurrent.futures
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOTK, OOT = ROOT / 'games/totk', ROOT / 'games/oot'
SWITCHES = ('TOTK_HIGHFPS_FIX', 'OOT_PHYSICS_STEPS', 'OOT_REALTIME', 'TOTK_EXPORT_IOS')
OFF = {'TOTK_HIGHFPS_FIX': '0', 'OOT_PHYSICS_STEPS': '0'}
#            program   its folder  its defines                                             words a site  a word the patch relies on
PROGRAMS = {'tk2':  (TOTK, ['-DSTEPS_TK2=1', '-DGAME_TOTK2=1', '-DGAME_NS2=1'], (6, 7, 8, 9, 10)),
            'v143': (TOTK, ['-DSTEPS_V143=1', '-DTOTK_GAME_V143=1'], (6, 7, 8, 9, 10)),
            'v121': (TOTK, ['-DSTEPS_V121=1', '-DTOTK_GAME_V121=1'], (6, 7, 8)),
            'v0':   (TOTK, ['-DSTEPS_V0=1'], (6, 7, 8)),
            'oot':  (OOT, ['-DSTEPS_OOT=1', '-DGAME_OOT=1', '-DGAME_NS2=1'], (6, 7, 8, 9, 10))}
NO_STEP = {'tk2': 4.16, 'v143': 4.16, 'v121': 4.16, 'v0': 4.16, 'oot': 2.08}   # the longest frame that gave no step


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64', 'runs the game\'s own instructions')
class PhysicsSteps(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            raise unittest.SkipTest('A C compiler is required')
        cls.directory = tempfile.TemporaryDirectory()

        def build(name):
            folder, defines, _ = PROGRAMS[name]
            # the patch file is included whole, for its one function: what that does not reach is left out of the link
            return subprocess.run(
                [compiler, '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations', '-Wno-unused-function',
                 '-Wno-unused-variable', *defines, '-I' + str(folder / 'runtime'),
                 '-I' + str(folder / 'third_party/d2r_gfx/gfx/nvn/include'), str(ROOT / 'tests/test_physics_steps.c'),
                 '-Wl,-dead_strip', '-o', str(Path(cls.directory.name) / name)], capture_output=True, text=True)
        with concurrent.futures.ThreadPoolExecutor(len(PROGRAMS)) as pool:
            results = dict(zip(PROGRAMS, pool.map(build, PROGRAMS)))
        failed = {name: r.stderr[-3000:] for name, r in results.items() if r.returncode}
        if failed:
            cls.directory.cleanup()
            raise AssertionError('\n'.join(f'{name}: {text}' for name, text in failed.items()))

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_mode(self, name, mode, **env):
        environment = {k: v for k, v in os.environ.items() if k not in SWITCHES} | env
        return subprocess.run([str(Path(self.directory.name) / name), mode], capture_output=True, text=True, env=environment, timeout=60)

    def assert_passes(self, name, mode, **env):
        result = self.run_mode(name, mode, **env)
        self.assertEqual(result.returncode, 0, name + '\n' + result.stdout + result.stderr)
        self.assertIn(f'0 failures; {mode}', result.stdout)
        return float(re.search(r'no step up to ([\d.]+) ms', result.stdout)[1]), result

    def test_as_shipped_a_short_frame_gets_no_step(self):
        """The fault, in the games' own words: this is what the patch is there for, and proves the harness sees it."""
        for name in PROGRAMS:
            with self.subTest(name):
                self.assertEqual(self.assert_passes(name, 'shipped')[0], NO_STEP[name])

    def test_patched_every_frame_gets_a_step(self):
        """1 to 70 ms, five counts, both places: never 0, and the shipped number wherever that is not 0."""
        for name in PROGRAMS:
            with self.subTest(name):
                longest, result = self.assert_passes(name, 'patched')
                self.assertEqual(longest, 0)
                self.assertIn('at least one physics step a frame at 2 sites', result.stderr)

    def test_the_switch_leaves_the_game_as_shipped(self):
        for name in PROGRAMS:
            with self.subTest(name):
                self.assertEqual(self.assert_passes(name, 'off', **OFF)[0], NO_STEP[name])

    def test_code_that_differs_is_refused(self):
        """Each word the veneer relies on, at both sites: the sum, the conversion, and all up to the call (which is why
        the link register and the flags are free there). And a veneer place that is in use."""
        jobs = [(name, f'mismatch-{site}-{word}') for name, (_, _, words) in PROGRAMS.items() for site in (0, 1) for word in words]
        jobs += [(name, 'space') for name in PROGRAMS]
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            for (name, mode), result in zip(jobs, pool.map(lambda job: self.run_mode(*job), jobs)):
                with self.subTest(f'{name} {mode}'):
                    self.assertEqual(result.returncode, 3, result.stdout + result.stderr)
                    self.assertRegex(result.stdout, r'runtime_fail: .*physics.step')

    def test_the_veneer_is_what_it_says(self):
        """The four words, as the assembler writes them."""
        text = (ROOT / 'shared/runtime/physics_steps.h').read_text()
        rows = re.findall(r'(0x[0-9a-f]{8}),\s*/\* (.*?)(?::|\s*\*/)', text[text.index('physics_steps_code['):])
        self.assertEqual([asm for _, asm in rows], ['fcvtzs w1, s0', 'cmp w1, #1', 'csinc w1, w1, wzr, gt', 'ret'])
        source = Path(self.directory.name) / 'veneer.s'
        source.write_text('.text\n' + ''.join(asm + '\n' for _, asm in rows))
        subprocess.run(['cc', '-arch', 'arm64', '-c', str(source), '-o', str(source.with_suffix('.o'))], check=True)
        dump = subprocess.run(['xcrun', 'otool', '-t', '-X', str(source.with_suffix('.o'))], capture_output=True, text=True, check=True).stdout
        self.assertEqual([f'0x{word}' for word in re.findall(r'\b[0-9a-f]{8}\b', dump)], [word for word, _ in rows])


class PatchLists(unittest.TestCase):
    """The start applies the patch in every program, and in the iPhone / iPad export, whose code is patched on the Mac."""
    def body(self, path, start):
        text = path.read_text()
        text = text[text.index(start):]
        return text[:text.index('\n}\n')]

    def test_every_program_applies_it(self):
        self.assertIn('patch_physics_steps(m, block);', self.body(TOTK / 'runtime/tk2_patches.h', 'static void tk2_patches('))
        self.assertIn('patch_physics_steps(m);', self.body(TOTK / 'runtime/game_patches_v143.c', 'void runtime_game_patches('))
        old = self.body(TOTK / 'runtime/game_patches.c', 'void runtime_game_patches(')
        on_the_phone, on_the_mac = old.split('patch_pchtxt(m);')
        self.assertIn('patch_physics_steps(m);', on_the_phone)   # there it only checks the words the export carries
        self.assertIn('patch_physics_steps(m);', on_the_mac)
        oot = self.body(OOT / 'runtime/game_patches_ns2.c', 'void runtime_game_patches(')
        self.assertLess(oot.index('patch_oot_timestep(m);'), oot.index('patch_oot_physics_steps(m);'))

    def test_the_export_is_not_left_out(self):
        """1.4.3 and 1.0.0 run on the iPhone and iPad with the measured frame step too."""
        for path in (TOTK / 'runtime/game_patches_v143.c', TOTK / 'runtime/game_patches.c'):
            self.assertNotIn('TOTK_EXPORT_IOS', self.body(path, 'static void patch_physics_steps('), path.name)


if __name__ == '__main__':
    unittest.main()
