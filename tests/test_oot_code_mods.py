"""Ocarina of Time's code mods (2026-12-04, user: "做 12"): a mod's main patches (.pchtxt / .ips) are merged into the
retail main before the rewrite (games/oot/build.py merge_mod_code over games/oot/scripts/mod_exefs.py --version oot), the
ranges they change go into the app (rewritten/oot/main.mod-edits.txt), and the runtime compares those bytes before and
after its own game patches at every start (runtime/mod_edits_guard.h, game_patches_ns2.c), so a mod that lands on a
site this runtime patches stops the start with the patch file and the address instead of being undone without a word.
An express update keeps a merged main only when it is the recorded rewrite of the merge made by this rewriter. No game
data: a synthetic NSO, a temporary work tree."""
import importlib.util
import hashlib
import unittest.mock
import json
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / 'games/oot'
sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_mod_exefs import BUILD_ID, TEXT, lz4, nso_bytes, pchtxt  # noqa: E402  the synthetic NSO of TOTK's merge test

OOT_BUILD_ID = 'e0f3ccfaf50065ae4ea01eb5aeb13b1a45da3348'
sys.path.insert(0, str(GAME / 'third_party/d2r'))   # nso_decode, as the merge imports it


def oot_build():
    spec = importlib.util.spec_from_file_location('oot_build_code_mods', GAME / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class AppBuildId(unittest.TestCase):
    def test_app_build_id_writer_uses_the_extracted_main_header(self):
        build = oot_build()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            main = root/'tree/extracted/oot/exefs/main'
            main.parent.mkdir(parents=True)
            build_id = BUILD_ID.ljust(20, b'\0')
            main.write_bytes(b'NSO0' + bytes(0x3c) + build_id + bytes(0x100))
            app_data = root/'app/Contents/Resources/totk'

            build.write_app_main_build_id(root/'tree', app_data)

            target = app_data/'extracted/oot/exefs/main.build-id'
            self.assertEqual(target.read_text(), build_id.hex().upper() + '\n')


class Merge(unittest.TestCase):
    """games/oot/scripts/mod_exefs.py --version oot, run as the build runs it (its own copy, in its own process)."""

    def run_merge(self, text):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            (d / 'exefs').mkdir()
            (d / 'exefs/main').write_bytes(nso_bytes())
            (d / 'mod/exefs').mkdir(parents=True)
            (d / 'mod/exefs/main.pchtxt').write_text(text)
            out = subprocess.run([sys.executable, '-B', str(GAME / 'scripts/mod_exefs.py'), 'apply', '--exefs', str(d / 'exefs'),
                                  '--mod', str(d / 'mod'), '--version', 'oot', '--output', str(d / 'merged/main'),
                                  '--report', str(d / 'report.json')], capture_output=True, text=True)
            report = json.loads((d / 'report.json').read_text()) if (d / 'report.json').is_file() else None
            merged = (d / 'merged/main').read_bytes() if (d / 'merged/main').is_file() else None
            return out, report, merged

    def test_a_pchtxt_for_this_main_is_merged_and_its_ranges_reported(self):
        out, report, merged = self.run_merge(pchtxt([(0x10, bytes.fromhex('1f2003d5')), (0x100, bytes.fromhex('c0035fd6'))]))   # nop; ret: code over the game's code
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertEqual(report['version'], 'oot')
        self.assertEqual(report['build_id'], BUILD_ID.hex())
        self.assertEqual([e for p in report['patches'] for e in p['edits']],
                         [{'address': '0x10', 'size': 4}, {'address': '0x100', 'size': 4}])
        self.assertIn(bytes.fromhex('1f2003d5'), merged)
        self.assertIn('its code 2 words from', out.stdout)
        self.assertNotIn('TOTK', out.stdout)          # its notes name Ocarina of Time's folders, not Tears of the Kingdom's

    def test_an_edit_in_the_padding_after_text_grows_the_text(self):
        # the community's code cave (OoT Character Select, Squadala): the padding after main's text, up to rodata
        out, report, merged = self.run_merge(pchtxt([(0x10, bytes.fromhex('1f2003d5')), (0x400, bytes.fromhex('c0035fd6'))]))
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        import struct as st
        self.assertEqual(st.unpack_from('<I', merged, 0x10 + 8)[0], 0x404)   # text size 0x400 -> 0x404

    def test_a_pchtxt_for_another_build_is_refused(self):
        out, report, _ = self.run_merge(pchtxt([(0x10, bytes.fromhex('deadbeef'))], build_id='00' * 16))
        self.assertNotEqual(out.returncode, 0)
        self.assertIn('another build of main', out.stdout + out.stderr)

    def test_only_the_rewriter_sites_are_listed_for_oot(self):
        out = subprocess.run([sys.executable, '-B', str(GAME / 'scripts/mod_exefs.py'), 'sites', '--version', 'oot',
                              '--build-id', OOT_BUILD_ID], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stderr)
        self.assertIn('in oot main', out.stdout)

    def test_the_pinned_version_file_names_main_build_id(self):
        pinned = json.loads((GAME / 'assets/expected-v131072.json').read_text())
        self.assertEqual(pinned['main_build_id'], OOT_BUILD_ID)


class SwitchTwoModule(unittest.TestCase):
    """Ocarina of Time's main is a Switch 2 SDK module: NSO flag bit 7 selects ZBIC, not LZ4 (2026-12-04: the first
    build with a mod stopped at "lz4 ... corrupt input"). The merge decodes segments as the rewriter does
    (third_party/d2r/nso_decode.py) and writes a module with neither compression bits nor bit 7."""

    def oot_merge(self):
        spec = importlib.util.spec_from_file_location('oot_mod_exefs_zbic', GAME / 'scripts/mod_exefs.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def test_segments_decode_through_the_rewriters_reader(self):
        merge = self.oot_merge()
        raw = bytearray(nso_bytes(compress=True))
        raw[0x0c] |= 0x80                                   # what the retail main says: ZBIC
        seen = []
        import nso_decode                                   # put on the path by the merge's first decode below
        def fake(payload, flags, expected):
            seen.append(flags)
            return __import__('lz4.block').block.decompress(payload, uncompressed_size=expected)
        with unittest.mock.patch.object(nso_decode, 'decompress_segment', fake):
            nso = merge.Nso(bytes(raw))
        self.assertEqual(len(seen), 3)
        self.assertTrue(all(flags & 0x80 for flags in seen))
        self.assertEqual(bytes(nso.image()[:len(TEXT)]), TEXT)
        out = merge.Nso(nso.encode(nso.image()))
        self.assertEqual(out.flags & (0b111 | 0x80), 0)     # uncompressed, no ZBIC selector left for the rewriter


class RewrittenWords(unittest.TestCase):
    def test_record_uses_oots_zbic_reader_and_binds_the_rewritten_image(self):
        helper_spec = importlib.util.spec_from_file_location('oot_rewritten_words', GAME/'scripts/rewritten_words.py')
        helper = importlib.util.module_from_spec(helper_spec)
        helper_spec.loader.exec_module(helper)
        import nso_decode

        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            retail = folder/'main'
            raw = bytearray(nso_bytes(compress=True, digests=False))
            raw[0x0c] |= 0x80
            retail.write_bytes(raw)
            decoded_flags = []

            def decompress(payload, flags, expected):
                decoded_flags.append(flags)
                return lz4.block.decompress(payload, uncompressed_size=expected)

            with unittest.mock.patch.object(nso_decode, 'decompress_segment', side_effect=decompress):
                image = bytearray(helper.Nso(bytes(raw)).image())
                struct.pack_into('<I', image, 0x10, 0x14000040)
                patched = folder/'main.patched.bin'
                patched.write_bytes(image)
                record = folder/'main.rewritten-words'
                count = helper.write(retail, patched, record)

            data = record.read_bytes()
            self.assertEqual(decoded_flags, [0x87, 0x87, 0x87, 0x87, 0x87, 0x87])
            self.assertEqual(data[:8], b'MNGWORD1')
            self.assertEqual(data[8:72].decode(), hashlib.sha256(image).hexdigest())
            n = struct.unpack_from('<I', data, 72)[0]
            self.assertEqual(count, n)
            self.assertEqual(struct.unpack_from(f'<{n}I', data, 76), (0x10,))


def oot_merge_module():
    spec = importlib.util.spec_from_file_location('oot_mod_exefs_map', GAME / 'scripts/mod_exefs.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def words(image, at, *values):
    for k, value in enumerate(values):
        image[at + 4 * k:at + 4 * k + 4] = value.to_bytes(4, 'little')


NOP, RET = 0xd503201f, 0xd65f03c0


class CodeMap(unittest.TestCase):
    """mod_exefs code_map: the mod's code is what its hooks reach (branches) and what its code points at (adr /
    adrp+add) when that decodes as code; the rest it changed is data, left as it is by the rewriter (2026-12-04: Fast
    Travel put 40,432 words of fonts and tables into main's text, 327 of them read like x18 instructions)."""

    def setUp(self):
        self.merge = oot_merge_module()
        self.retail = bytearray(0x200)
        words(self.retail, 0, *([NOP] * 16))                   # retail code 0x0..0x40, zero padding after it

    def mod(self, cave):
        merged = bytearray(self.retail)
        words(merged, 0x10, 0x1400003c)                         # the hook: b 0x100
        for at, values in cave.items():
            words(merged, at, *values)
        return merged

    def test_code_and_data_are_told_apart(self):
        merged = self.mod({0x100: (0x2a0303f2,                  # mov w18, w3: the mod's code uses x18
                                   0x100001e1,                  # adr x1, 0x140: a function of its own
                                   0x100002c2,                  # adr x2, 0x160: a table
                                   0x17ffffc2),                 # b 0x14: back to the game
                           0x140: (0x91000652, RET),            # add x18, x18, #1; ret
                           0x160: (0x84c0a401, 0x2a0303f2),     # an SVE word, then a word that reads as mov w18, w3
                           0x180: (0xf9400252,)})               # ldr x18, [x18]: nobody reaches it
        code, data, layout = self.merge.code_map(bytes(self.retail), merged, 0x200)
        self.assertEqual(sorted(code), [0x10, 0x100, 0x104, 0x108, 0x10c, 0x140, 0x144])
        self.assertEqual(sorted(data), [0x160, 0x164, 0x180])
        self.assertEqual(layout['special_in_code'], {'x18': 2})
        self.assertEqual(layout['special_in_data'], 2)
        self.assertEqual((layout['hooks'], layout['pointer_entries'], layout['data_pointers']), (1, 1, 1))

    def test_a_hook_into_something_the_cpu_does_not_run_is_refused(self):
        merged = self.mod({0x100: (0x84c0a401,)})               # ld1rh {z1.h}: SVE, not on the Switch 2's CPU
        with self.assertRaisesRegex(self.merge.ModError, 'cannot be followed'):
            self.merge.code_map(bytes(self.retail), merged, 0x200)

    def test_a_computed_jump_is_refused(self):
        merged = self.mod({0x100: (0xd61f0060,)})               # br x3: a switch table the rewriter cannot follow
        with self.assertRaisesRegex(self.merge.ModError, 'computed jump'):
            self.merge.code_map(bytes(self.retail), merged, 0x200)

    def test_a_function_the_mod_made_unused_enters_nothing(self):
        # main's two functions, 0x0 and 0x40, in a minimal MOD0 / eh_frame_hdr table, as patch_nso.py reads it
        import struct as st
        words(self.retail, 0, *([NOP] * 15), RET)
        words(self.retail, 0x4, 0x1c0)                                          # MOD0 at 0x1c0
        words(self.retail, 0x40, 0xd503237f, 0xa9bf7bfd, 0x910003fd, RET)        # pacibsp; stp; mov x29, sp; ret
        self.retail[0x1c0:0x1c4] = b'MOD0'
        st.pack_into('<i', self.retail, 0x1c0 + 16, 0x20)                       # eh_frame_hdr at 0x1e0
        self.retail[0x1e0:0x1e4] = bytes([1, 0x03, 0x03, 0x3B])
        st.pack_into('<II', self.retail, 0x1e4, 0, 2)
        st.pack_into('<iiii', self.retail, 0x1ec, 0x0 - 0x1e0, 0, 0x40 - 0x1e0, 0)
        self.assertEqual(self.merge.function_starts(bytes(self.retail), 0x200), [0x0, 0x40])
        merged = self.mod({0x100: (0x17ffffc5,)})                              # the hook's cave: b 0x14, back
        # OoT Character Select's way (2026-12-04): data over a function it made unused, keeping a word equal to main's
        words(merged, 0x40, 0x539)                                              # udf #0x539
        words(merged, 0x48, 0x79616c50, 0x435f7265)                             # "Play" (decodes), "er_C" (does not)
        code, data, layout = self.merge.code_map(bytes(self.retail), merged, 0x200)
        self.assertTrue({0x40, 0x48, 0x4c} <= data, sorted(hex(a) for a in data))
        self.assertIn(0x100, code)

    def test_the_data_file_holds_ranges(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / 'main.data'
            self.merge.write_data_words(path, {0x160, 0x164, 0x180})
            self.assertEqual(path.read_text().splitlines()[1:], ['0x160 8', '0x180 4'])

    def test_the_rewriter_and_structck_skip_the_data(self):
        rewriter = (GAME / 'third_party/d2r/patch_nso.py').read_text()
        self.assertIn("DATA_WORDS = data_words(src, TEXT_END)", rewriter)
        self.assertEqual(rewriter.count('if o in DATA_WORDS: continue') + rewriter.count('if address in DATA_WORDS: continue'), 3)
        check = (GAME / 'third_party/d2r/structck.py').read_text()
        self.assertIn("if o not in DATA}", check)                                  # not counted as code
        self.assertIn("_touched = sorted(o for o in DATA if W(pat, o) != W(orig, o))", check)   # and left as merged


class Build(unittest.TestCase):
    """build.py: --mod reaches the merge, the ranges file, the express update's rule."""

    def setUp(self):
        self.build = oot_build()
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.tree = Path(self.tmp.name)
        (self.tree / 'third_party/d2r').mkdir(parents=True)
        (self.tree / 'third_party/d2r/patch_nso.py').write_text('# rewriter\n')
        (self.tree / 'rewritten/oot').mkdir(parents=True)
        (self.tree / 'rewritten/oot/main.patched.bin').write_bytes(b'modded rewrite')
        (self.tree / 'extracted/oot').mkdir(parents=True)

    def merged(self):
        return dict(rewriter_sha256=self.build.sha(self.tree / 'third_party/d2r/patch_nso.py'),
                    rewritten_main_sha256=self.build.sha(self.tree / 'rewritten/oot/main.patched.bin'),
                    patches=[dict(file='exefs/fast.pchtxt', edits=[dict(address='0x5bf770', size=8), dict(address='0x10', size=4)])])

    def test_the_ranges_file_lists_every_edit(self):
        path = self.tree / 'rewritten/oot' / self.build.MOD_EDITS
        self.build.write_mod_edits(path, self.merged())
        lines = path.read_text().splitlines()
        self.assertTrue(lines[0].startswith('#'))
        self.assertEqual(lines[1:], ['0x5bf770 8 exefs/fast.pchtxt', '0x10 4 exefs/fast.pchtxt'])

    def test_the_express_update_keeps_only_the_recorded_rewrite(self):
        merged = self.merged()
        (self.tree / self.build.MOD_REPORT).write_text(json.dumps(merged))
        self.build.write_mod_edits(self.tree / 'rewritten/oot' / self.build.MOD_EDITS, merged)
        self.assertEqual(self.build.mod_rewrite_current(self.tree), '')
        (self.tree / 'rewritten/oot/main.patched.bin').write_bytes(b'something else')
        self.assertIn('not the recorded rewrite', self.build.mod_rewrite_current(self.tree))
        (self.tree / 'rewritten/oot/main.patched.bin').write_bytes(b'modded rewrite')
        (self.tree / 'third_party/d2r/patch_nso.py').write_text('# another rewriter\n')
        self.assertIn('rewriter changed', self.build.mod_rewrite_current(self.tree))
        (self.tree / self.build.MOD_REPORT).unlink()
        self.assertIn('no record', self.build.mod_rewrite_current(self.tree))

    def test_build_sources_take_mod_and_carry_the_ranges(self):
        src = (GAME / 'build.py').read_text()
        self.assertNotIn('args.update or args.dlc or args.mod', src)           # --mod is no longer refused
        self.assertIn("merged=merge_mod_code(tree,mod,run,py) if mod else None", src)
        self.assertIn("source=tree/MOD_MAIN if modded else code/name", src)    # main is rewritten from the merged module
        self.assertIn("clone_file(tree/'rewritten/oot'/MOD_EDITS,rewrites/MOD_EDITS)", src)   # the app carries the ranges
        self.assertIn("not mod_rewrite_current(tree)", src)                     # the express update's rule
        app = (ROOT / 'build_app.py').read_text()
        self.assertRegex(app, r"if title == '0400486024DEC000':\n\s+return build_oot\(args, dump\)")
        at = app.index("if title == '0400486024DEC000':")
        self.assertIn("if args.mod and NS2.get(title or '', {}).get('version') not in ('tk2', 'bw2'):", app[at:at + 400])   # the other
        # Switch 2 games still refuse it; Tears of the Kingdom NS2 and Breath of the Wild NS2 merge it as 1.4.3 does (build_app.step_code_ns2)


class Guard(unittest.TestCase):
    """runtime/mod_edits_guard.h compiled on its own, and where game_patches_ns2.c calls it."""

    PROBE = r'''
#include "mod_edits_guard.h"
int main(void) {
    uint8_t code[64]; for (int i = 0; i < 64; i++) code[i] = (uint8_t)i;
    ModEdits me; char err[256];
    if (mod_edits_parse("# merged\n0x10 4 exefs/a.pchtxt\n0x20 8 exefs/b.ips\n", sizeof code, &me, err, sizeof err)) { puts(err); return 1; }
    printf("%u %zu %s %s\n", me.n, me.bytes, me.e[0].file, me.e[1].file);
    if (mod_edits_snapshot(&me, code)) return 1;
    uint64_t at = 0;
    printf("%d\n", mod_edits_changed(&me, code, &at));
    code[0x30] = 0xff;                                  /* a patch outside the ranges */
    printf("%d\n", mod_edits_changed(&me, code, &at));
    code[0x22] = 0xee;                                  /* a patch inside b.ips's range */
    int i = mod_edits_changed(&me, code, &at);
    printf("%d %#llx\n", i, (unsigned long long)at);
    mod_edits_free(&me);
    printf("%d\n", mod_edits_parse("0x3c 8 x\n", sizeof code, &me, err, sizeof err));   /* past the module's end */
    puts(err);
    printf("%d\n", mod_edits_parse("0x10 0 x\n", sizeof code, &me, err, sizeof err));   /* an empty range */
    printf("%d\n", mod_edits_parse("zz 4 x\n", sizeof code, &me, err, sizeof err));     /* no offset */
    return 0;
}
'''

    def test_the_guard_finds_a_change_inside_a_range_only(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = Path(d) / 'probe.c', Path(d) / 'probe'
            src.write_text(self.PROBE)
            made = subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-I' + str(GAME / 'runtime'),
                                   str(src), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(made.returncode, 0, made.stderr)
            out = subprocess.run([str(exe)], capture_output=True, text=True).stdout.splitlines()
        self.assertEqual(out[0], '2 12 exefs/a.pchtxt exefs/b.ips')
        self.assertEqual(out[1], '-1')
        self.assertEqual(out[2], '-1')
        self.assertEqual(out[3], '1 0x22')
        self.assertEqual(out[4], '-1')
        self.assertIn('outside main', out[5])
        self.assertEqual(out[6:], ['-1', '-1'])

    def test_the_game_patches_are_bracketed_by_the_guard(self):
        src = (GAME / 'runtime/game_patches_ns2.c').read_text()
        body = src[src.index('void runtime_game_patches(Module *m) {'):]
        opened, own, checked, acquire = (body.index('mod_edits_open(m, &mod_edits);'), body.index('patch_oot_timestep(m);'),
                                         body.index('mod_edits_verify(m, &mod_edits);'), body.index('getenv("TOTK_EXCL_ACQUIRE")'))
        self.assertLess(opened, own)            # copied before this runtime's own patches
        self.assertLess(own, checked)           # compared after them
        self.assertLess(checked, acquire)       # and before the exclusive-acquire pass, which changes the mod's ldxr too
        self.assertIn('"rewritten/" TOTK_GAME_DIR "/main.mod-edits.txt"', src)
        self.assertTrue(re.search(r'runtime_fail\("a code mod changes code this runtime patches itself', src))



class SdkBodies(unittest.TestCase):
    """A code mod can call an SDK nn::fs function's body without an import (2026-12-04: Fast Travel calls
    nn::fs::MountSdCard so, and the body asked for Horizon's fsp-srv, which stopped the game). The loader makes each body
    the runtime serves jump to the same host function its imports get, and the SD card is the data folder's sdmc."""

    def test_the_loader_redirects_served_fs_bodies_before_the_game_patches(self):
        src = (GAME / 'runtime/loader.c').read_text()
        body = src[src.index('static void redirect_fs_bodies(void) {'):]
        body = body[:body.index('\n}\n')]
        self.assertIn('strncmp(s->name,"_ZN2nn2fs",9)', body)               # only nn::fs functions
        self.assertIn('runtime_fs_override(s->name)', body)                 # only the ones this runtime serves
        self.assertIn('s->size<16', body)                                   # room for the 16-byte jump
        self.assertIn('0x58000050u,0xd61f0200u', body)                      # ldr x16, #8; br x16
        self.assertIn('runtime_hle_wrap_named(p,s->name)', body)            # the same host stack switch as an import
        main = src[src.index('for(unsigned i=0;i<NM;i++)relocate(&modules[i]);'):]
        self.assertLess(main.index('redirect_fs_bodies();'), main.index('runtime_game_patches(&modules[i])'))
        self.assertIn('if(!getenv("TOTK_EXPORT_IOS"))redirect_fs_bodies();', src)   # never into exported iOS code

    def test_the_sd_card_is_the_data_folders_sdmc(self):
        src = (GAME / 'runtime/fs_host.c').read_text()
        self.assertIn('{"_ZN2nn2fs11MountSdCardEPKc", mount_sdcard}', src)
        mount = src[src.index('static unsigned mount_sdcard(const char *name) {'):]
        self.assertIn('/sdmc', mount[:mount.index('\n}\n')])
        self.assertIn('M_SD', mount[:mount.index('\n}\n')])



class StubArea(unittest.TestCase):
    """The runtime's own code for main (time step, resolution and aspect veneers, VR hooks) goes to the alignment gap
    before the patch area on the Mac, not the text padding, which code mods use as their cave (2026-12-04)."""

    def test_one_start_and_end_for_every_stub(self):
        area = (GAME / 'runtime/oot_stub_area.h').read_text()
        self.assertIn('m->key_off + 0x4000', area)                          # the Mac: the gap before the patch area
        self.assertIn('getenv("TOTK_EXPORT_IOS")', area)                    # the iPhone export keeps the padding
        for name in ('runtime/oot_timestep.h', 'runtime/oot_vr.h'):
            src = (GAME / name).read_text()
            self.assertNotIn('text_end + 15', src, name)
            self.assertIn('oot_pad_begin(m)', src, name)
        patches = (GAME / 'runtime/game_patches_ns2.c').read_text()
        oot = patches[patches.index('static float oot_internal_scale'):patches.index('void runtime_game_patches(Module *m)')]
        self.assertNotIn('text_end + 15', oot)
        self.assertNotIn('text_end + 0x3fff', oot)
        self.assertGreaterEqual(oot.count('oot_pad_begin(m)'), 5)

    def test_the_gap_is_read_execute_when_it_holds_code(self):
        loader = (GAME / 'runtime/loader.c').read_text()
        seal = loader[loader.index('static void seal(Module *m) {'):loader.index('static void check_permissions')]
        self.assertIn('if(stub_gap_used(m))', seal)
        self.assertIn('PROT_READ|PROT_EXEC)==0,"stub gap RX"', seal)
        check = loader[loader.index('static void check_permissions'):]
        self.assertIn('gap_code&&off>=m->key_off+0x4000&&off<m->patch_off', check[:check.index('\n}\n')])


if __name__ == '__main__':
    unittest.main()
