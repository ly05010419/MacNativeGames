"""A rendering is written back into the memory pool it was made for, or nowhere (nvn_wb_target.inc), in every game.

The write-back takes a rendering off its list, waits for the GPU and then writes the texture's memory. The game may
finalize the pool on another thread in between and its heap hands the address to something else; ten players' logs of
December 2026 say that the two really meet. Until then any live pool at that address would do, and 17 games did not ask
at all.

tests/writeback_pool_end.m is built with each game's whole nvn_mtl.m, its dirty-page tracker and the layout code. The Metal
device is a stand-in, so no GPU is needed; the pool ends at each of the places where the write-back waits. And the GPU can
write into a pool that shares a page with its neighbours (nvn_pool_buffer.inc): seven more of those logs. A second test
does that on the GPU itself, and runs the renderers' own probe. macOS with clang and a Metal 4 SDK; skipped elsewhere."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_file_handles import GAMES, GENERATED, includes, runtimes  # noqa: E402

HARNESS = Path(__file__).with_name('writeback_pool_end.m')
FRAMEWORKS = [w for f in ('Cocoa', 'Metal', 'MetalFX', 'QuartzCore', 'CoreVideo', 'ImageIO', 'UniformTypeIdentifiers', 'IOKit')
              for w in ('-framework', f)]
NO_METAL4 = 77   # the harness's exit code
MISSING = re.compile(r'^\s+"(_\w+)", referenced from:', re.M)
# games/totk builds three more than test_file_handles lists
ALSO = {'totk 1.0.0': [], 'botw ns2': ['-DGAME_BOTW2=1', '-DGAME_NS2=1'], 'splatoon raiders': ['-DGAME_SPLR=1', '-DGAME_NS2=1']}


def games():
    """[(name, its third_party/d2r_gfx/gfx, clang switches)] for every game with a renderer."""
    all_of_them = runtimes() + [(name, GAMES / 'totk', ['-DGAME_TOTK_RT=1', *defines]) for name, defines in ALSO.items()]
    found = []
    for name, folder, defines in all_of_them:
        gfx = folder / 'third_party/d2r_gfx/gfx'
        if (gfx / 'nvn/nvn_mtl.m').exists():
            found.append((name, gfx, ['-std=gnu11', *map(str, defines), *includes(folder), f"-I{gfx / 'nvn'}"]))
    return found


def clang(*args):
    return subprocess.run(['xcrun', 'clang', *map(str, args)], capture_output=True, text=True)


def features(text):
    """What this game's write-back has, as switches for the harness: from the renderer after the preprocessor."""
    record = re.search(r'typedef struct \{([^{}]*)\} wb_ent;', text).group(1)
    own_bytes = re.search(r'uint8_t \*(snap|cpu_before)\b', record)
    return [*(['-DHAS_STAGE'] if re.search(r'\bstage_fence\b', record) else []),
            *(['-DHAS_AHEAD'] if re.search(r'\bint pre_read\(', text) else []),
            *([f'-DOWN_BYTES={own_bytes.group(1)}'] if own_bytes else [])]


def stand_ins(missing, objects):
    """Assembly for what the renderer names and this program does not have: functions return 0, variables are 0."""
    called = set()
    for o in objects:
        relocations = subprocess.run(['xcrun', 'otool', '-rv', str(o)], capture_output=True, text=True, check=True).stdout
        called |= set(re.findall(r'\bBR26\s+\S+\s+(_\w+)', relocations))
    functions, variables = sorted(missing & called), sorted(missing - called)
    return '\n'.join(['.text', '.p2align 2', *(f'.globl {f}\n{f}:' for f in functions), 'mov x0, #0', 'ret',
                      *(f'.comm {v},64,3' for v in variables), ''])


def build(game, out, main=HARNESS, renderer=None, on_the_gpu=False):
    """(0, program) or (exit code, clang's output): main, which includes the game's whole renderer. renderer: another nvn_mtl.m
    in its place; on_the_gpu: for this Mac's GPU, and with the NVN calls that the renderer's own probe goes through."""
    name, gfx, switches = game
    renderer = renderer or gfx / 'nvn/nvn_mtl.m'
    out = Path(out) / re.sub(r'\W', '_', name)
    out.mkdir()
    for file, text in GENERATED.items():
        (out / file).write_text(text)
    switches = [*switches, f'-I{out}', '-w', '-O0']
    text = clang('-E', '-P', '-fobjc-arc', *switches, renderer)
    if text.returncode:
        return text.returncode, text.stderr
    objects = []
    sources = [main, gfx / 'nvn/nvn_dirty.c', gfx / 'nvn/nvn_tex.c', gfx / 'tex/nvn_deswizzle.c']
    harness = ['-fobjc-arc', f'-DNVN_MTL_M="{renderer}"', *features(text.stdout)]
    if on_the_gpu:
        harness.append('-DON_THE_GPU')
        if re.search(r'\bint mtl_probe_writeback\(void\) \{', text.stdout):
            sources += [gfx / 'nvn/hle_nvn.c', gfx / 'nvn/nvn_thunks.S', gfx / 'tex/nvn_fmt_mtl.c']
            harness.append('-DHAS_PROBE')
    for source in sources:
        objects.append(out / f'{source.stem}.o')
        built = clang(*switches, *(harness if source is main else []), '-c', source, '-o', objects[-1])
        if built.returncode:
            return built.returncode, built.stderr
    link = [*objects, *FRAMEWORKS, '-Wl,-dead_strip', '-o', out / 'harness']
    linked = clang(*link)
    if linked.returncode:
        (out / 'stand_ins.s').write_text(stand_ins(set(MISSING.findall(linked.stderr)), objects))
        linked = clang(*link, out / 'stand_ins.s')
        if linked.returncode:
            return linked.returncode, linked.stderr
    return 0, out / 'harness'


def build_and_run(game, out, renderer=None, on_the_gpu=False):
    """(exit code, output) of this test's harness with that game's renderer."""
    code, program = build(game, out, renderer=renderer, on_the_gpu=on_the_gpu)
    if code != 0:
        return code, program
    r = subprocess.run([str(program)], capture_output=True, text=True, errors='replace', timeout=120)
    return r.returncode, r.stdout + r.stderr[-1500:]


def metal4_sdk():
    sdk = subprocess.run(['xcrun', '--sdk', 'macosx', '--show-sdk-path'], capture_output=True, text=True).stdout.strip()
    return (Path(sdk) / 'System/Library/Frameworks/Metal.framework/Headers/MTL4CommandQueue.h').exists()


@unittest.skipUnless(platform.system() == 'Darwin' and platform.machine() == 'arm64' and shutil.which('xcrun') and metal4_sdk(),
                     'macOS on Apple silicon with a Metal 4 SDK')
class PoolEndsDuringWriteBack(unittest.TestCase):
    def test_every_game(self):
        tested = games()
        self.assertGreaterEqual(len(tested), 38)
        with tempfile.TemporaryDirectory() as out, ThreadPoolExecutor(os.cpu_count()) as pool:
            results = list(pool.map(lambda game: build_and_run(game, out), tested))
        for (name, _, _), (code, output) in zip(tested, results):
            with self.subTest(game=name):
                self.assertEqual(code, 0, output[-3000:])
                self.assertRegex(output, r'(?m)^ok: \d{3,} checks, 0 wrong$')

    def test_on_the_gpu(self):
        """A pool beside a read-only page, and the renderer's own probe of its write-back where it has one. They need no game,
        only a Metal 4 GPU. That probe had been failing in Breath of the Wild for three weeks when it was next run by hand
        (December 2026), and without nvn_pool_buffer.inc the GPU's writes were lost in 40 of these 41 builds."""
        first, *others = games()
        with tempfile.TemporaryDirectory() as out, ThreadPoolExecutor(4) as pool:
            result = build_and_run(first, out, on_the_gpu=True)
            if result[0] == NO_METAL4:
                self.skipTest('no Metal 4 GPU')
            results = [result, *pool.map(lambda game: build_and_run(game, out, on_the_gpu=True), others)]
        self.assertGreaterEqual(len(results), 38)
        for (name, _, _), (code, output) in zip([first, *others], results):
            with self.subTest(game=name):
                self.assertEqual(code, 0, output[-3000:])
                self.assertRegex(output, r'(?m)^ok: \d+ checks$')
        self.assertGreaterEqual(sum("\nthe renderer's own probe\n" in f'\n{output}' for _, output in results), 16)


if __name__ == '__main__':
    unittest.main()
