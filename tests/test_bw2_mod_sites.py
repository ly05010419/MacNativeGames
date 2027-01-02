"""Breath of the Wild, Nintendo Switch 2 Edition (GAME_BOTW2 / bw2): reserved runtime patch sites
(games/totk/scripts/bw2_runtime_sites.txt), mod_exefs.py refusal protection and build_app.py --mod enablement.

Kept separate from tests/test_bw2_patches.py. Run with BW2_SITES_WRITE=1 to regenerate
games/totk/scripts/bw2_runtime_sites.txt after adding or moving a patch in one of SITE_HEADERS."""
import argparse
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
TOTK = ROOT / 'games/totk'
RUNTIME = TOTK / 'runtime'
SCRIPTS = TOTK / 'scripts'
TABLE = SCRIPTS / 'bw2_runtime_sites.txt'
BW2_TITLE = '04007EF00011E000'
BW2_EXPECTED = json.loads((ROOT / 'games/botw2/assets/expected-v1.9.0.json').read_text())
BW2_BUILD_ID = BW2_EXPECTED['main_build_id']

sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(SCRIPTS))
import build_app    # noqa: E402
import mod_exefs    # noqa: E402
import patch_sites  # noqa: E402

HEADER_COMMENT = (
    "# The words of Breath of the Wild, Nintendo Switch 2 Edition main's text that the runtime's patches check or write\n"
    "# (tests/test_bw2_mod_sites.py writes it with BW2_SITES_WRITE=1; scripts/patch_sites.py reads it)\n"
)


SITE_HEADERS = ('bw2_patches.h', 'bw2_canvas.h', 'botw_mouse_camera.h', 'botw_picked.h', 'bw2_font_capture.h')


def derive_bw2_data_sites():
    """Extract {offset: original_word} from Bw2DataWord tables (.rodata/.data) in SITE_HEADERS."""
    found = {}
    for name in SITE_HEADERS:
        text = (RUNTIME / name).read_text()
        for match in re.finditer(r'Bw2DataWord\s+\w+\[\]\s*=\s*\{(.*?)\};', text, re.S):
            body = re.sub(r'/\*.*?\*/', '', match.group(1), flags=re.S)
            body = re.sub(r'//.*', '', body)
            for entry in re.findall(r'\{([^{}]+)\}', body):
                parts = [part.strip() for part in entry.split(',')]
                offset = int(parts[0].rstrip('uU'), 0)
                original = int(parts[1].rstrip('uU'), 0)
                found[offset] = original
    return found


def derive_bw2_sites():
    """Deterministically extract {offset: original_word} from every EditionWord table in SITE_HEADERS."""
    found = {}
    for name in SITE_HEADERS:
        text = (RUNTIME / name).read_text()
        consts = {m.group(1): int(m.group(2), 16)
                  for m in re.finditer(r'\b([A-Z][A-Z0-9_]*)\s*=\s*(0x[0-9a-fA-F]+)', text)}
        for match in re.finditer(r'EditionWord\s+\w+\[\]\s*=\s*\{(.*?)\};', text, re.S):
            body = re.sub(r'/\*.*?\*/', '', match.group(1), flags=re.S)
            body = re.sub(r'//.*', '', body)
            for entry in re.findall(r'\{([^{}]+)\}', body):
                parts = [part.strip() for part in entry.split(',')]
                expr, original = parts[0], int(parts[1].rstrip('uU'), 16)
                if '+' in expr:
                    lhs, rhs = (part.strip() for part in expr.split('+', 1))
                    offset = consts[lhs] + int(rhs, 0)
                elif expr in consts:
                    offset = consts[expr]
                else:
                    offset = int(expr.rstrip('uU'), 16)
                if offset in found and found[offset] != original:
                    raise AssertionError(f'conflicting original word at main+{offset:#x}')
                found[offset] = original
    return found


def format_sites_table(offsets):
    return HEADER_COMMENT + ''.join(f'{offset:#x}\n' for offset in sorted(offsets))


def synthetic_bw2_nso(text_size=0x2000):
    """A minimal uncompressed NSO carrying bw2's 20-byte build ID and text large enough to include main+0x1220."""
    text = bytes((i * 7 + 3) & 0xff for i in range(text_size))
    rodata = bytes((i * 11 + 5) & 0xff for i in range(0x100))
    data = bytes((i * 13 + 9) & 0xff for i in range(0x40))
    ro_addr, data_addr = text_size + 0x1000, text_size + 0x2000
    segments = [(text, 0), (rodata, ro_addr), (data, data_addr)]
    header = bytearray(0x100)
    header[0:4] = b'NSO0'
    struct.pack_into('<I', header, 0x0c, 0b111 << 3)     # segment digests present, uncompressed
    offset = 0x100
    for index, (payload, address) in enumerate(segments):
        struct.pack_into('<IIII', header, 0x10 + 16 * index, offset, address, len(payload), address)
        header[0xa0 + 32 * index:0xc0 + 32 * index] = hashlib.sha256(payload).digest()
        struct.pack_into('<I', header, 0x60 + 4 * index, len(payload))
        offset += len(payload)
    struct.pack_into('<I', header, 0x3c, 0x20)
    header[0x40:0x54] = bytes.fromhex(BW2_BUILD_ID)
    return bytes(header) + b''.join(payload for payload, _ in segments)


PROBE_C = r'''
#include "runtime.h"
#include "game_patches.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static jmp_buf fail_env;
static int catch_fail;
static const char *fail_msg;

_Noreturn void runtime_fail(const char *message) {
    fail_msg = message;
    if (catch_fail) longjmp(fail_env, 1);
    fprintf(stderr, "unexpected runtime_fail: %s\n", message);
    exit(3);
}
void *runtime_symbol(const char *name) { (void)name; return NULL; }
int mfxup_output_enabled(void) { return 0; }
void dm_gfx_set_flag(const char *name, int v) { (void)name; (void)v; }
void *runtime_hle_wrap_named(void *fn, const char *name) { (void)name; return fn; }
int runtime_mouse_enabled(void) { return 0; }
uint64_t runtime_now_ns(void) { return 0; }
int runtime_setting_word(const char *name, char *word, size_t size) { (void)name; (void)word; (void)size; return 0; }
void runtime_setting_save(const char *name, const char *word, const char *what) { (void)name; (void)word; (void)what; }

enum {
    FILE_SIZE = 0x23178a8, TEXT_END = 0x16627f0, RO_OFF = 0x1663000, DATA_OFF = 0x1c70000,
    KEY_OFF = 0x1fa0000, PATCH_OFF = 0x1fb0000, DATA_PAGE = 0x2318000, SIZE = DATA_PAGE + 0x4000,
};

typedef struct { uint32_t off, word; } SiteWord;
static SiteWord sites[512], data_sites[256];
static unsigned nsites, ndata;

static void reset_image(uint8_t *image) {
    for (unsigned i = 0; i < nsites; i++) memcpy(image + sites[i].off, &sites[i].word, 4);
    for (unsigned i = 0; i < ndata; i++) memcpy(image + data_sites[i].off, &data_sites[i].word, 4);
    memset(image + FILE_SIZE, 0, SIZE - FILE_SIZE);
}

int main(void) {
    char kind; uint32_t off, word;
    while (scanf(" %c %x %x", &kind, &off, &word) == 3) {
        if (kind == 'T' && nsites < 512) sites[nsites++] = (SiteWord){off, word};
        else if (kind == 'D' && ndata < 256) data_sites[ndata++] = (SiteWord){off, word};
    }
    uint8_t *image = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (image == MAP_FAILED) { perror("mmap"); return 4; }
    uint32_t *initial = calloc(TEXT_END / 4, sizeof(uint32_t));
    if (!initial) return 4;
    for (unsigned i = 0; i < nsites; i++) initial[sites[i].off / 4] = sites[i].word;
    Module m = {.name = "main", .base = image, .size = SIZE, .file_size = FILE_SIZE, .text_end = TEXT_END,
                .ro_off = RO_OFF, .data_off = DATA_OFF, .patch_off = PATCH_OFF, .key_off = KEY_OFF};

    /* 1. Every checked word must be in sites[], and no word outside sites[] may be written. */
    reset_image(image);
    catch_fail = 0;
    runtime_game_patches(&m);
    unsigned written_in = 0, written_out = 0;
    for (uint32_t off = 0; off < TEXT_END; off += 4) {
        uint32_t now;
        memcpy(&now, image + off, 4);
        if (now != initial[off / 4]) {
            if (initial[off / 4]) written_in++;
            else { fprintf(stderr, "wrote unlisted site main+%#x\n", off); written_out++; }
        }
    }
    if (written_out) return 5;

    /* 2. Every single listed site must be actively checked by runtime_game_patches(). */
    unsigned unchecked = 0;
    for (unsigned i = 0; i < nsites; i++) {
        reset_image(image);
        uint32_t bad = sites[i].word ^ 1u;
        memcpy(image + sites[i].off, &bad, 4);
        catch_fail = 1;
        fail_msg = NULL;
        if (setjmp(fail_env) == 0) {
            runtime_game_patches(&m);
            fprintf(stderr, "unchecked site main+%#x\n", sites[i].off);
            unchecked++;
        }
    }
    catch_fail = 0;
    free(initial);
    munmap(image, SIZE);
    if (unchecked) return 6;
    printf("ok sites=%u written=%u\n", nsites, written_in);
    return 0;
}
'''


class Bw2RuntimeSitesTable(unittest.TestCase):
    def test_table_matches_bw2_headers_deterministically(self):
        derived = derive_bw2_sites()
        self.assertGreater(len(derived), 100)
        self.assertTrue(all(offset % 4 == 0 and 0 < offset < 0x16627f0 for offset in derived))
        expected_text = format_sites_table(derived)
        if os.environ.get('BW2_SITES_WRITE') == '1':
            TABLE.write_text(expected_text)
        self.assertEqual(TABLE.read_text(), expected_text,
                         'run tests/test_bw2_mod_sites.py with BW2_SITES_WRITE=1 after changing ' + ', '.join(SITE_HEADERS))

    def test_patch_sites_loads_bw2_table_and_build_id(self):
        derived = derive_bw2_sites()
        reserved = patch_sites.sites('bw2', BW2_BUILD_ID)
        found = {site.offset for site in reserved}
        self.assertEqual(len(patch_sites.bw2_runtime_sites()), len(derived))
        self.assertTrue(set(derived) <= found)
        self.assertEqual(reserved, patch_sites.sites('bw2', BW2_BUILD_ID[:32]))
        # Representative anchor from each patch group.
        for offset in (0x1220, 0x52074, 0x252548, 0x8c9f68, 0x9eacc8, 0xb69760,
                       0xdb6df0, 0xdb6e20, 0xf36900, 0xf38f4c, 0xf3da48, 0xf59070,
                       0x1125f68, 0x13cc988, 0x1400fa8, 0x16606d0,
                       0xf26600, 0xdb6de8, 0xfbfb6c, 0x1450f24, 0xfc3124, 0xfc4160, 0x1421464, 0x13cc998, 0x9ff660, 0x88a350,
                       0x7c03c0, 0xf3c7a4, 0x13ce22c, 0x13cfa50, 0xdb5774):
            self.assertTrue(patch_sites.overlaps([(offset, 4)], reserved), hex(offset))

    @unittest.skipUnless(sys.platform == 'darwin', 'compiles game_patches_ns2.c on macOS')
    def test_runtime_game_patches_bijection_with_table(self):
        """Compile game_patches_ns2.c with GAME_BOTW2 and verify that runtime_game_patches() checks every listed site
        and neither checks nor writes any text word outside bw2_runtime_sites.txt (both 4K and native-5K modes)."""
        compiler = shutil.which('cc') or shutil.which('clang')
        if not compiler:
            self.skipTest('A C compiler is required for the bw2 site probe')
        derived = derive_bw2_sites()
        data_sites = derive_bw2_data_sites()
        stdin = (''.join(f'T {off:x} {word:x}\n' for off, word in sorted(derived.items())) +
                 ''.join(f'D {off:x} {word:x}\n' for off, word in sorted(data_sites.items())))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src, exe = root / 'probe.c', root / 'probe'
            src.write_text(PROBE_C)
            build = subprocess.run(
                [compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                 '-DGAME_BOTW2=1', '-DGAME_NS2=1',
                 '-I' + str(RUNTIME), '-I' + str(TOTK / 'third_party/d2r_gfx/gfx/nvn/include'),
                 str(src), str(RUNTIME / 'game_patches_ns2.c'), '-framework', 'CoreFoundation', '-o', str(exe)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            clean_env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')}
            clean_env['TOTK_SHADOW_RES'] = '2048'   # off by default: its words are checked only when it is on
            clean_env['TOTK_SURVEY'] = '1'          # off by default: bench-cam words are checked only when survey is on
            for label, five_k in (('4k', False), ('5k', True)):
                with self.subTest(label):
                    run_dir = root / label
                    run_dir.mkdir()
                    if five_k:
                        mark = run_dir / 'extracted/bw2/native-5k'
                        mark.parent.mkdir(parents=True)
                        mark.write_text('5120x2880\n')
                    done = subprocess.run([str(exe)], input=stdin, capture_output=True, text=True,
                                          cwd=run_dir, env=clean_env, timeout=30)
                    self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                    self.assertIn(f'ok sites={len(derived)}', done.stdout)
            # TOTK_ASPECT and TOTK_PCHTXT are supported on GAME_BOTW2: no misleading "not supported" warning.
            aspect_env = dict(clean_env, TOTK_ASPECT='21:9')
            ran = subprocess.run([str(exe)], input=stdin, capture_output=True, text=True,
                                 cwd=root / '4k', env=aspect_env, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertNotIn('TOTK_PCHTXT and TOTK_ASPECT are not supported', ran.stderr)

    def test_bw2_pchtxt_header_and_dirty_split_parity(self):
        import emit_botw_pchtxt_sites
        self.assertEqual((RUNTIME / 'bw2_pchtxt_sites.h').read_text(), emit_botw_pchtxt_sites.render('bw2'))
        dirty = (TOTK / 'third_party/d2r_gfx/gfx/nvn/nvn_dirty.c').read_text()
        self.assertIn('defined(GAME_BOTW) || defined(GAME_BOTW2)', dirty)
        obj = (TOTK / 'third_party/d2r_gfx/gfx/nvn/nvn_obj.h').read_text()
        self.assertIn('#if defined(GAME_OOT) || defined(GAME_BOTW2)', obj)


class Bw2ModExefs(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.exefs = self.root / 'exefs'
        self.exefs.mkdir()
        (self.exefs / 'main').write_bytes(synthetic_bw2_nso())
        self.mod = self.root / 'Mod'
        (self.mod / 'exefs').mkdir(parents=True)
        self.output = self.root / 'merged/main'
        self.report = self.root / 'merged/mod-exefs.json'

    def apply(self):
        stream = io.StringIO()
        with contextlib.redirect_stdout(stream):
            return mod_exefs.apply(argparse.Namespace(
                exefs=self.exefs, mod=self.mod, version='bw2',
                output=self.output, report=self.report, subsdk_runtime=False))

    def test_merges_valid_pchtxt_and_records_bw2_reserved_sites(self):
        (self.mod / 'exefs/nop.pchtxt').write_text(
            f'@nsobid-{BW2_BUILD_ID}\n@flag offset_shift 0x100\n@enabled\n40 1f2003d5\n@stop\n')
        report = self.apply()
        self.assertEqual(report['status'], 'pass')
        self.assertEqual(report['version'], 'bw2')
        self.assertEqual(report['build_id'], BW2_BUILD_ID[:32])
        self.assertEqual(report['reserved_sites'], len(patch_sites.sites('bw2', BW2_BUILD_ID)))
        self.assertEqual(bytes(mod_exefs.Nso(self.output.read_bytes()).image())[0x40:0x44], bytes.fromhex('1f2003d5'))

    def test_merges_ips_named_after_bw2_build_id(self):
        payload = bytes.fromhex('1f2003d5')
        ips = b'IPS32' + (0x100 + 0x40).to_bytes(4, 'big') + len(payload).to_bytes(2, 'big') + payload + b'EEOF'
        (self.mod / 'exefs' / f'{BW2_BUILD_ID[:32].upper()}.ips').write_bytes(ips)
        report = self.apply()
        self.assertEqual(report['status'], 'pass')
        self.assertEqual(report['edit_bytes'], 4)

    def test_refuses_patch_overlapping_bw2_reserved_site(self):
        (self.mod / 'exefs/bad.pchtxt').write_text(
            f'@nsobid-{BW2_BUILD_ID}\n@flag offset_shift 0x100\n@enabled\n1220 1f2003d5\n@stop\n')
        with self.assertRaisesRegex(mod_exefs.ModError, r'bw2_runtime_sites\.txt.*0x1220'):
            self.apply()
        self.assertFalse(self.output.exists())

    def test_refuses_patch_for_switch_1_botw_or_tk2(self):
        for other_id in ('cd57b23fa4bbad650000000000000000', '6fc84352f8ff29908d3e708f11be183a'):
            with self.subTest(other_id):
                (self.mod / 'exefs/other.pchtxt').write_text(
                    f'@nsobid-{other_id}\n@flag offset_shift 0x100\n@enabled\n40 1f2003d5\n@stop\n')
                with self.assertRaisesRegex(mod_exefs.ModError, 'another build of main'):
                    self.apply()


class Bw2BuildAppMod(unittest.TestCase):
    """build_app.py --mod for bw2: step_code_ns2 merges the mod's main patches and binds the rewritten hash, and
    main_ns2 permits --mod for bw2 while still refusing unsupported NS2 games and --install-mod-romfs."""

    NAMES = ('main', 'main.npdm', 'rtld', 'sdk', 'subsdk0')

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.tree = self.root / 'work/totk'
        exefs = self.tree / 'extracted/bw2/exefs'
        romfs = self.tree / 'extracted/bw2/romfs'
        exefs.mkdir(parents=True)
        romfs.mkdir(parents=True)
        for name in self.NAMES:
            (exefs / name).write_bytes(name.encode())
        (romfs / 'romfs.bin').write_bytes(b'romfs-bytes')
        sha = lambda data: hashlib.sha256(data).hexdigest()
        (romfs / 'index.json').write_text(json.dumps(dict(romfs_sha256=sha(b'romfs-bytes'))))
        self.expected = dict(
            display_version='1.9.0',
            exefs_sha256={name: sha(name.encode()) for name in self.NAMES},
            rewritten_sha256={f'{name}.patched.bin': sha(f'rewritten {name}'.encode())
                              for name in ('main', 'sdk', 'subsdk0')},
            romfs=dict(size=len(b'romfs-bytes'), sha256=sha(b'romfs-bytes')),
        )
        self.mod = self.root / 'Mod'
        (self.mod / 'exefs').mkdir(parents=True)
        self.rewrites, self.merges = [], []

    def merge(self, tree, mod, version, logs):
        self.merges.append((mod, version))
        staged = tree / f'extracted/{version}/mod-exefs'
        staged.mkdir(parents=True, exist_ok=True)
        (staged / 'main').write_bytes(b'patched bw2 main')
        return dict(folder=str(mod), folder_sha256='f', build_id=BW2_BUILD_ID[:32],
                    patches=[dict(edit_count=1)], edit_bytes=4, reserved_sites=len(derive_bw2_sites()),
                    retail_main_sha256='r', patched_main_sha256='p' * 64, rewritten_main_sha256=None,
                    rewriter_sha256='w', notes=[]), tree / f'extracted/{version}/mod-exefs.json'

    def run_cmd(self, command, log, cwd=None, env=None, quiet=True):
        source, out, name = command[2], Path(command[3]), command[4]
        self.rewrites.append((name, Path(source).relative_to(self.tree).as_posix()))
        data = (b'rewritten patched bw2 main' if Path(source).name == 'main' and 'mod-exefs' in str(source)
                else f'rewritten {name}'.encode())
        (out / f'{name}.patched.bin').write_bytes(data)

    def run_step(self, mod):
        g = dict(build_app.NS2[BW2_TITLE])
        patches = (
            mock.patch.dict(build_app.VERSIONS, {'bw2': self.expected}),
            mock.patch.object(build_app, 'merge_mod_exefs', side_effect=self.merge),
            mock.patch.object(build_app, 'run', side_effect=self.run_cmd),
            mock.patch.object(build_app, 'say'),
        )
        for p in patches:
            p.start()
            self.addCleanup(p.stop)
        (self.tree / 'extracted/bw2/elf').mkdir(parents=True, exist_ok=True)
        (self.tree / 'extracted/bw2/elf/main-inventory.json').write_text('{}')
        build_app.step_code_ns2(self.tree, self.root / 'bw2.nup', g, {}, self.root / 'logs', mod=mod)
        return json.loads((self.tree / 'analysis/bw2-port/phase12-validation.json').read_text())

    def test_step_code_ns2_merges_and_binds_bw2_mod(self):
        report = self.run_step(self.mod)
        self.assertEqual(self.merges, [(self.mod, 'bw2')])
        self.assertIn(('main', 'extracted/bw2/mod-exefs/main'), self.rewrites)
        self.assertIn(('sdk', 'extracted/bw2/exefs/sdk'), self.rewrites)
        self.assertIn(('subsdk0', 'extracted/bw2/exefs/subsdk0'), self.rewrites)
        merged_sha = hashlib.sha256(b'rewritten patched bw2 main').hexdigest()
        self.assertEqual(report['module_file_sha256']['rewritten/bw2/main.patched.bin'], merged_sha)
        self.assertEqual(report['module_file_sha256']['extracted/bw2/exefs/main'], self.expected['exefs_sha256']['main'])
        self.assertEqual(report['mod_exefs']['rewritten_main_sha256'], merged_sha)
        self.assertEqual(report['mod_exefs']['reserved_sites'], len(derive_bw2_sites()))

    def test_main_ns2_allows_mod_for_bw2_and_refuses_other_ns2_games(self):
        def make_args(**overrides):
            base = dict(platform='macos', update=None, dlc=None, mod=self.mod, install_mod_romfs=False,
                        out=self.root / 'out.app', work=self.root / 'work', shared_fonts=None,
                        native_5k=None, mac_game_data=None, ios_game_data='bundle', device_gpu=None)
            base.update(overrides)
            return argparse.Namespace(**base)

        # bw2 passes the --mod version gate (stopped cleanly by a sentinel in check_folders, before any real build work).
        class Sentinel(Exception):
            pass
        with mock.patch.object(build_app, 'ns2_source_title', return_value=BW2_TITLE), \
             mock.patch.object(build_app, 'ns2_holds_update', return_value=True), \
             mock.patch.object(build_app, 'check_folders', side_effect=Sentinel):
            with self.assertRaises(Sentinel):
                build_app.main_ns2(make_args(), self.root / 'bw2.nup')

        # Other NS2 games (e.g. Donkey Kong Bananza) are still refused for --mod.
        with mock.patch.object(build_app, 'ns2_source_title', return_value='040074A01BF12000'):
            with self.assertRaisesRegex(build_app.BuildError, r'--mod \(code patches\) is for'):
                build_app.main_ns2(make_args(), self.root / 'dkb.nup')

        # --install-mod-romfs stays refused for Switch 2 games, bw2 included.
        with mock.patch.object(build_app, 'ns2_source_title', return_value=BW2_TITLE):
            with self.assertRaisesRegex(build_app.BuildError, '--install-mod-romfs'):
                build_app.main_ns2(make_args(install_mod_romfs=True), self.root / 'bw2.nup')


if __name__ == '__main__':
    unittest.main()
