"""The shader upload the host used to read too early (CHANGELOG section 10), and the readers that must not drift back.

The game uploads every shader with nvnCommandBufferCopyBufferToBuffer into a CPU_NO_ACCESS | SHADER_CODE pool and
calls nvnProgramSetShaders right after. The host's execution of that copy logs the write and encodes a Metal blit, so
a reader that dereferences the guest pointer can see zeros -- which is how a boot handed the translator 512 zero bytes.

The reproduction is probe-gpu-shader-upload, which fails with the direct read (TOTK_PROBE_NEGATIVE=1) and passes with
shader_code_snapshot. These tests do not repeat it; they check what a text test can: that the probe is reachable from
the command line, and that no reader inside prog_get reads the guest pointer again -- a drift the probe would only
catch on a machine with a GPU.
"""
import re
import subprocess
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tests'))
from game_build import game_text  # noqa: E402  a game's file as the game compiles it (unification)

HERE = Path(__file__).resolve().parents[1]
NVN_MTL = HERE / 'third_party/d2r_gfx/gfx/nvn/nvn_mtl.m'


def prog_get_body():
    source = game_text(NVN_MTL)
    start = source.index('static __unsafe_unretained NvProg *prog_get(const prog_t *cp) {')
    end = source.index('static int prog_resolve(NvProg *o, int may_skip) {', start)
    return source[start:end]


class TheProbeIsReachable(unittest.TestCase):
    def test_the_mode_is_registered_everywhere_it_has_to_be(self):
        for path, needle in (('runtime/loader.c', '"probe-gpu-shader-upload"'),
                             ('runtime/gpu_path_probe.m', 'mtl_probe_shader_upload()'),
                             ('third_party/d2r_gfx/gfx/nvn/nvn_mtl.h', 'int mtl_probe_shader_upload(void);'),
                             ('third_party/d2r_gfx/gfx/nvn/nvn_mtl.m', '#include "nvn_shader_upload_probe.h"')):
            self.assertIn(needle, game_text((HERE / path)), f'{path} does not reach the probe')

    def test_the_probe_keeps_its_negative_control(self):
        """Without it the reproduction is gone: a probe that only passes proves nothing about the reader it replaced."""
        probe = game_text((HERE / 'third_party/d2r_gfx/gfx/nvn/nvn_shader_upload_probe.h'))
        self.assertIn('TOTK_PROBE_NEGATIVE', probe)
        self.assertIn('g_shader_snap_off', probe)
        self.assertIn('g_shader_snap_off', game_text(NVN_MTL))

    def test_the_probe_reads_before_committing(self):
        """The reads must happen while the copy is only a logged write: a commit before them tests nothing."""
        probe = game_text((HERE / 'third_party/d2r_gfx/gfx/nvn/nvn_shader_upload_probe.h'))
        body = probe[probe.index('mtl_sub_copy('):]
        self.assertLess(body.index('shader_code_snapshot('), body.index('mtl_sub_commit()'),
                        'the snapshot must be taken before the submission is committed')


class EveryPreTranslationReaderUsesTheSnapshot(unittest.TestCase):
    def test_prog_get_never_dereferences_the_guest_pointer(self):
        body = prog_get_body()
        bad = [line.strip() for line in body.splitlines()
               if re.search(r'\(uintptr_t\)\s*p->sd\[i\]\.data', line)]
        self.assertEqual([], bad, 'a reader in prog_get went back to the guest pointer')

    def test_the_named_readers_take_the_snapshot(self):
        body = prog_get_body()
        self.assertIn('snap[i] = shader_code_snapshot(p->sd[i].data, length);', body)
        self.assertIn('sph_keeps_memory(snap[i]', body)          # the program header the audit named
        self.assertIn('CC_SHA256_Update(&ctx,code_bytes,length)', body)   # the shader key
        self.assertIn('totk_rt_variant(@(key),st,control,code_bytes', body)   # what the translator is handed
        self.assertIn('o->code[st]=code_bytes', body)            # kept for an async answer (prog_resolve)

    def test_the_snapshot_is_kept_for_the_programs_life(self):
        """prog_resolve re-reads o->code[st] later, when guest memory need not hold the shader any more."""
        source = game_text(NVN_MTL)
        snapshot = source[source.index('static const uint8_t *shader_code_snapshot(uint64_t data, uint32_t length) {'):]
        snapshot = snapshot[:snapshot.index('\n}\n')]
        self.assertIn('pend_materialize(data, want, length, 0)', snapshot)
        self.assertNotIn('free(slots[', snapshot)


if __name__ == '__main__':
    unittest.main()
