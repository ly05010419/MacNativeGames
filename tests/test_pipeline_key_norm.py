"""Every game's runtime gives one pipeline one key, as Tears of the Kingdom's does (games/totk nvn_pso_skey.h pso_key_norm,
2026-10-22; user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！").

- What gets cleared: a target's blend factors when it does not blend, and, outside a merged pass, the write mask and blend
  bit of a colour target the pass does not have. No Metal pipeline reads them (nvn_mtl.m skips a target without a format,
  and reads the blend factors only under the target's blend bit).
- Where: when a key is made (nvn_mtl.m pso_key_fill) and when a recorded one is read (nvn_pso_skey.h pso_skey_parse).
- Why it must match: the shader list keeps its rows so (games/totk/scripts/shader_list.py pipeline_key), and the pipeline
  archive a port's packaging makes from the list is keyed so (tools/port_app/pipelines.py, the runtime's pipeline-archive
  mode).

Before 2026-12-10 twenty games kept whatever earlier draws had left in those fields.
- Animal Crossing had recorded 987 render pipelines on this Mac with 987 keys; 915 of them changed once cleared, which left
  546 pipelines.
- The pipelines its list named (cleared) were then never the ones the game asked for, so its packaged archive missed in
  play, and a scene met "new" pipelines again whenever its draws came in another order.

The second test compiles each game's own nvn_pso_skey.h into a small program and checks its pso_skey_parse against the
list tool's pipeline_key, key by key."""
import itertools
from concurrent.futures import ThreadPoolExecutor
import importlib.util
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GFX = 'third_party/d2r_gfx/gfx/nvn'
HARNESS = r'''// Reads pipeline keys (hex, one per line); prints each as this runtime's pso_skey_parse leaves it, "-" when refused.
#import <Foundation/Foundation.h>
@interface NvShader : NSObject { @public char key[80]; int stage; } @end
@implementation NvShader @end
#include "nvn_pso_skey.h"
int main(void) {
    char line[4096];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\n")] = 0;
        pso_skey sk; char out[sizeof sk * 2 + 1];
        if (pso_skey_parse(line, &sk)) { puts("-"); continue; }
        pso_skey_hex(&sk, out); puts(out);
    }
    return 0;
}
'''
VARIANT = 'a' * 64 + '-' + 'b' * 12 + '_b'


def games():
    """The games whose runtime makes render pipeline keys (nvn_mtl.m pso_key_fill)."""
    return sorted(p.parts[-6] for p in ROOT.glob(f'games/*/{GFX}/nvn_mtl.m')
                  if 'static void pso_key_fill(' in p.read_text(errors='replace'))


def list_tool():
    spec = importlib.util.spec_from_file_location('shader_list_for_keys', ROOT / 'games/totk/scripts/shader_list.py')
    module = importlib.util.module_from_spec(spec)
    sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
    try:
        spec.loader.exec_module(module)
    finally:
        sys.path.remove(str(ROOT / 'games/totk/scripts'))
    return module


def key(merged, cfmt, blend_en, chmask):
    """A 544-byte pso_skey (the layout every runtime has: shader_list.py SKEY_*) with something in every blend factor."""
    b = bytearray(544)
    b[0:len(VARIANT)] = VARIANT.encode()
    b[80:80 + len(VARIANT)] = VARIANT.encode()
    b[161] = 4   # fs_stage
    b[162] = merged
    struct.pack_into('<8I', b, 216, *cfmt)
    struct.pack_into('<II', b, 260, blend_en, chmask)
    for i in range(8):
        struct.pack_into('<Q', b, 272 + 8 * i, 0x0123456789abcd00 + i + 1)
    return b.hex()


def keys():
    formats = ([70] + [0] * 7, [70, 71] + [0] * 6, [70, 0, 71] + [0] * 5, [0] * 8, [70] * 8)
    return [key(m, f, e, c) for m, f, e, c in itertools.product((0, 1), formats, (0, 0b1, 0b10, 0b101, 0xff),
                                                                    (0xf, 0xff, 0xffffffff))]


class PipelineKeys(unittest.TestCase):
    def test_every_game_makes_its_keys_so(self):
        missing = []
        for game in games():
            text = (ROOT / f'games/{game}/{GFX}/nvn_mtl.m').read_text(errors='replace')
            body = re.search(r'\nstatic void pso_key_fill\(pso_key \*k,[^)]*\bint lmap\) \{\n.*?\n\}\n', text, re.S)
            if body is None or 'pso_key_norm(k, lmap);' not in body.group(0):
                missing.append(game)
        self.assertEqual(missing, [], 'pso_key_fill must end with pso_key_norm(k, lmap), as games/totk nvn_mtl.m does')

    @unittest.skipUnless(shutil.which('clang'), 'needs clang')
    def test_every_game_reads_recorded_keys_as_the_shader_list_keeps_them(self):
        tool, given = list_tool(), keys()
        want = [tool.pipeline_key(k) for k in given]
        self.assertGreater(sum(w != k for w, k in zip(want, given)), len(given) // 2, 'the keys exercise the clearing')
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'harness.m'
            source.write_text(HARNESS)

            def parsed(game):
                folder, program = ROOT / f'games/{game}/{GFX}', Path(tmp) / game
                built = subprocess.run(['clang', '-x', 'objective-c', '-fobjc-arc', '-std=gnu11', '-Wno-unused-function',
                                        f'-I{folder}', f'-I{folder}/include', str(source), '-framework', 'Foundation',
                                        '-o', str(program)], capture_output=True, text=True)
                if built.returncode:
                    return game, None, built.stderr[-2000:]
                out = subprocess.run([str(program)], input='\n'.join(given) + '\n', capture_output=True, text=True, check=True)
                return game, out.stdout.split(), ''
            with ThreadPoolExecutor(8) as pool:
                results = list(pool.map(parsed, games()))
        wrong = {}
        for game, got, error in results:
            if got is None:
                wrong[game] = f'its nvn_pso_skey.h does not compile on its own: {error}'
            elif got != want:
                wrong[game] = f'{sum(g != w for g, w in zip(got, want))} of {len(want)} keys read otherwise'
        self.assertEqual(wrong, {}, 'pso_skey_parse must end with pso_key_norm(&out->k, out->merged), as games/totk does')

    def test_the_games_are_found(self):
        self.assertIn('totk', games())
        self.assertIn('acnh', games())


if __name__ == '__main__':
    unittest.main()
