"""Breath of the Wild NS2 (GAME_BOTW2) Upgrade Pack (aocup:, AOC index 3) TOTK_ROMFS_MODS overlay tests.

Compiles the real games/totk/runtime/aoc_romfs.c with -DGAME_BOTW2=1 -DGAME_NS2=1 -Wall -Wextra -Werror against a
minimal host harness and synthetic TOTKRFS1 images for AOC index 1 (aoc:) and AOC index 3 (aocup:), with no game data.
"""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'games/totk/scripts'))
sys.path.insert(0, str(ROOT / 'tests'))

import make_mod_manifest  # noqa: E402
import mod_folder  # noqa: E402
from tools.builder import botw_formats as F, controller_mods, games, mod_botw, mod_library, mod_tools  # noqa: E402
from tools.builder_jobs import tabs  # noqa: E402

RUNTIME = ROOT / 'games/totk/runtime'
GFX_INC = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn/include'

HARNESS = r'''
#include "aoc_romfs.c"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static jmp_buf fail_jmp;
static int fail_armed;
static char fail_msg[1024];

_Noreturn void runtime_fail(const char *message) {
    snprintf(fail_msg, sizeof fail_msg, "%s", message ? message : "(null)");
    if (fail_armed) longjmp(fail_jmp, 1);
    fprintf(stderr, "UNEXPECTED FAIL: %s\n", fail_msg);
    exit(99);
}

void runtime_boot_progress(const char *stage, uint64_t done, uint64_t total) { (void)stage; (void)done; (void)total; }
void dm_guest_write_prepare(void *addr, size_t size) { (void)addr; (void)size; }

/* Minimal game-data lookup reading key-value lines from TOTK_GAME_DATA/<file>. */
static char kv_buf[32][128];
static unsigned kv_next;
static const char *read_kv(const char *file, const char *key) {
    const char *dir = getenv("TOTK_GAME_DATA");
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir ? dir : ".", file);
    FILE *f = fopen(path, "r");
    if (!f) runtime_fail("missing game data file");
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char k[128], v[128];
        if (sscanf(line, "%127s %127s", k, v) == 2 && !strcmp(k, key)) {
            fclose(f);
            char *out = kv_buf[kv_next++ % 32];
            snprintf(out, 128, "%s", v);
            return out;
        }
    }
    fclose(f);
    runtime_fail("missing game data key");
}
uint64_t runtime_game_number(const char *file, const char *key) { return strtoull(read_kv(file, key), NULL, 0); }
const char *runtime_game_sha256(const char *file, const char *key) { return read_kv(file, key); }
void runtime_game_data_path(const char *file, char *out, size_t cap) {
    const char *dir = getenv("TOTK_GAME_DATA");
    snprintf(out, cap, "%s/%s", dir ? dir : ".", file);
}

static int read_all(const char *path, char *out, size_t cap, int64_t *size_out) {
    uint64_t h = 0;
    unsigned r = runtime_aoc_open(&h, path, 1);
    if (r) return (int)r;
    int64_t sz = -1;
    if (runtime_aoc_size(&sz, h)) { runtime_aoc_close(h); return -1; }
    if (size_out) *size_out = sz;
    uint64_t got = 0;
    if ((size_t)sz > cap) { runtime_aoc_close(h); return -2; }
    if (runtime_aoc_read(&got, h, 0, out, (uint64_t)sz) || got != (uint64_t)sz) { runtime_aoc_close(h); return -3; }
    runtime_aoc_close(h);
    return 0;
}

#define CHECK(c, what) do { if (!(c)) { fprintf(stderr, "CHECK FAILED: %s\n", what); return 2; } } while (0)

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *mode = argv[1];

    if (!strcmp(mode, "overlay")) {
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount aocup");
        CHECK(runtime_aoc_mount("aoc", 1, NULL, 0) == 0, "mount aoc");

        /* 1. Overlaid file larger than original: size, full read, offset/slice read, EOF clamp, entry_type. */
        int type = -1;
        CHECK(runtime_aoc_entry_type(&type, "aocup:/UI/StockItem/Armor_001_Head.sbitemico") == 0 && type == 1, "overlaid file type");
        CHECK(runtime_aoc_entry_type(&type, "aocup:/UI/StockItem") == 0 && type == 0, "overlaid parent dir type");
        char buf[256]; int64_t sz = 0;
        CHECK(read_all("aocup:/UI/StockItem/Armor_001_Head.sbitemico", buf, sizeof buf, &sz) == 0, "read overlaid larger");
        const char *want_large = "MODDED_LARGER_ICON_PAYLOAD_FOR_ARMOR_001_HEAD";
        CHECK(sz == (int64_t)strlen(want_large) && !memcmp(buf, want_large, (size_t)sz), "overlaid larger bytes");

        uint64_t h = 0, got = 0;
        CHECK(runtime_aoc_open(&h, "aocup:/UI/StockItem/Armor_001_Head.sbitemico", 1) == 0, "open overlaid for slice");
        CHECK(runtime_aoc_read(&got, h, 7, buf, 6) == 0 && got == 6 && !memcmp(buf, "LARGER", 6), "offset slice read");
        CHECK(runtime_aoc_read(&got, h, (int64_t)strlen(want_large) - 4, buf, 32) == 0 && got == 4 && !memcmp(buf, "HEAD", 4), "EOF clamp read");
        CHECK(runtime_aoc_read(&got, h, (int64_t)strlen(want_large) + 1, buf, 4) == INVALID, "past-EOF offset rejected");
        runtime_aoc_close(h);

        /* Double close on overlaid handle must stop via handle_close_fail without crashing. */
        fail_armed = 1;
        if (!setjmp(fail_jmp)) { runtime_aoc_close(h); CHECK(0, "double close must fail"); }
        fail_armed = 0;
        CHECK(strstr(fail_msg, "close invalid add-on content handle") && strstr(fail_msg, "already closed"), "double close msg");

        /* 2. Overlaid file smaller than original. */
        CHECK(read_all("aocup:/Pack/Bootup.pack", buf, sizeof buf, &sz) == 0, "read overlaid smaller");
        CHECK(sz == 5 && !memcmp(buf, "SMALL", 5), "overlaid smaller bytes");

        /* 3. aocup:-only file with orig="-" in manifest (e.g. .TexH.sbfres). */
        CHECK(read_all("aocup:/Model/Armor_001.TexH.sbfres", buf, sizeof buf, &sz) == 0, "read overlaid TexH");
        CHECK(sz == 11 && !memcmp(buf, "MODDED_TEXH", 11), "overlaid TexH bytes");

        /* 4. Non-overridden aocup: file falls back to original image. */
        CHECK(read_all("aocup:/Model/Unchanged.TexH.sbfres", buf, sizeof buf, &sz) == 0, "read fallback file");
        CHECK(sz == 14 && !memcmp(buf, "ORIG_UNCHANGED", 14), "fallback bytes");

        /* 5. Manifest file that exists only in conorig: (not in aocup:) returns NOT_FOUND on aocup:. */
        CHECK(runtime_aoc_open(&h, "aocup:/Actor/OnlyInConorig.sbactorpack", 1) == NOT_FOUND, "conorig-only file not in aocup");

        /* 6. Protected NS2 files must NEVER be overridden, even when listed in manifest.tsv. */
        const char *prot[][2] = {
            {"aocup:/.nrr/AllDll.Nin_Ounce_NVN2.nrr", "ORIG_NRR"},
            {"aocup:/.nro/libPorterDll.Nin_Ounce_NVN2.snro", "ORIG_NRO"},
            {"aocup:/System/Rouleau/rouleau_resource-legacy.Nin_Ounce_NVN2.ssarc", "ORIG_ROULEAU"},
            {"aocup:/System/AoCUpgradeVersion.txt", "1\n"},
            {"aocup:/Pack/Bootup_Graphics.pack", "ORIG_NVN2_SHADERS"},
            {"aocup:/Shader/uking_mat.product.sbfsha", "ORIG_SBFSHA"},
            {"aocup:/Shader/custom.sharcb", "ORIG_SHARCB"},
        };
        for (size_t k = 0; k < sizeof prot / sizeof prot[0]; k++) {
            CHECK(read_all(prot[k][0], buf, sizeof buf, &sz) == 0, prot[k][0]);
            CHECK(sz == (int64_t)strlen(prot[k][1]) && !memcmp(buf, prot[k][1], (size_t)sz), prot[k][0]);
        }

        /* 7. Switch 1 DLC (index 1, aoc:) is NEVER overlaid. */
        CHECK(read_all("aoc:/Pack/Bootup.pack", buf, sizeof buf, &sz) == 0, "read aoc1");
        CHECK(sz == 14 && !memcmp(buf, "DLC1_BOOTUP_OK", 14), "aoc1 untouched by TOTK_ROMFS_MODS");

        puts("PASS: overlay");
        return 0;
    }

    if (!strcmp(mode, "disabled")) {
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount aocup disabled");
        char buf[256]; int64_t sz = 0;
        CHECK(read_all("aocup:/UI/StockItem/Armor_001_Head.sbitemico", buf, sizeof buf, &sz) == 0, "read orig icon");
        CHECK(sz == 9 && !memcmp(buf, "ORIG_ICON", 9), "orig icon bytes when disabled");
        puts("PASS: disabled");
        return 0;
    }

    if (!strcmp(mode, "expect-mount-fail")) {
        fail_armed = 1;
        if (!setjmp(fail_jmp)) {
            runtime_aoc_mount("aocup", 3, NULL, 0);
            fprintf(stderr, "expected mount failure, succeeded instead\n");
            return 3;
        }
        fail_armed = 0;
        printf("FAIL_MSG:%s\n", fail_msg);
        return 0;
    }

    if (!strcmp(mode, "tamper-after-mount")) {
        CHECK(argc == 3, "need file path to tamper");
        CHECK(runtime_aoc_mount("aocup", 3, NULL, 0) == 0, "mount before tamper");
        FILE *f = fopen(argv[2], "wb");
        CHECK(f != NULL, "reopen mod file");
        fputs("TAMPERED_BYTES_DIFFERENT_SIZE!", f);
        fclose(f);
        uint64_t h = 0;
        fail_armed = 1;
        if (!setjmp(fail_jmp)) {
            runtime_aoc_open(&h, "aocup:/Pack/Bootup.pack", 1);
            fprintf(stderr, "expected open failure after tamper, succeeded instead\n");
            return 4;
        }
        fail_armed = 0;
        printf("FAIL_MSG:%s\n", fail_msg);
        return 0;
    }

    return 2;
}
'''


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def make_volume(vol_dir: Path, files: dict[str, bytes]) -> tuple[int, str, str]:
    vol_dir.mkdir(parents=True, exist_ok=True)
    image, rows, strings = bytearray(), bytearray(), bytearray()
    for path in sorted(files):
        blob = files[path]
        name = path.encode() + b'\0'
        rows += struct.pack('<QQII', len(image), len(blob), len(strings), len(name))
        image += blob
        strings += name
    index = struct.pack('<8sQQ', b'TOTKRFS1', len(files), 24 + len(rows)) + rows + strings
    (vol_dir / 'romfs.bin').write_bytes(image)
    (vol_dir / 'runtime-index.bin').write_bytes(index)
    return len(image), sha256_bytes(bytes(image)), sha256_bytes(index)


AOC1_FILES = {
    'Pack/Bootup.pack': b'DLC1_BOOTUP_OK',
}

AOC3_FILES = {
    '.nro/libPorterDll.Nin_Ounce_NVN2.snro': b'ORIG_NRO',
    '.nrr/AllDll.Nin_Ounce_NVN2.nrr': b'ORIG_NRR',
    'Model/Armor_001.TexH.sbfres': b'ORIG_TEXH',
    'Model/Unchanged.TexH.sbfres': b'ORIG_UNCHANGED',
    'Pack/Bootup.pack': b'ORIG_BOOTUP_PACK_BYTES',
    'Pack/Bootup_Graphics.pack': b'ORIG_NVN2_SHADERS',
    'Shader/custom.sharcb': b'ORIG_SHARCB',
    'Shader/uking_mat.product.sbfsha': b'ORIG_SBFSHA',
    'System/AoCUpgradeVersion.txt': b'1\n',
    'System/Rouleau/rouleau_resource-legacy.Nin_Ounce_NVN2.ssarc': b'ORIG_ROULEAU',
    'UI/StockItem/Armor_001_Head.sbitemico': b'ORIG_ICON',
}


@unittest.skipUnless(sys.platform == 'darwin', 'compiled macOS runtime test')
class AocupOverlayRuntime(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = shutil.which('clang')
        if not cc:
            raise unittest.SkipTest('clang is required')
        cls.build_dir = Path(tempfile.mkdtemp())
        src = cls.build_dir / 'harness.c'
        src.write_text(HARNESS)
        cls.exe = cls.build_dir / 'aocup_overlay_test'
        built = subprocess.run(
            [cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
             '-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1',
             f'-I{RUNTIME}', f'-I{GFX_INC}',
             str(src), '-framework', 'CoreFoundation', '-o', str(cls.exe)],
            capture_output=True, text=True, timeout=60,
        )
        if built.returncode != 0:
            raise AssertionError(f'failed to compile aoc_romfs.c harness:\n{built.stderr}')

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.build_dir, ignore_errors=True)

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, self.tmp)
        self.aoc_root = self.tmp / 'aoc'
        self.game_data = self.tmp / 'game-data'
        self.game_data.mkdir()
        sz1, img1, idx1 = make_volume(self.aoc_root / '1', AOC1_FILES)
        sz3, img3, idx3 = make_volume(self.aoc_root / '3', AOC3_FILES)
        (self.game_data / 'aoc-config.txt').write_text(
            'AOC_PRESENT_MASK 5\n'
            f'AOC1_IMAGE_SIZE {sz1}\nAOC1_IMAGE_SHA256 {img1}\nAOC1_INDEX_SHA256 {idx1}\n'
            f'AOC3_IMAGE_SIZE {sz3}\nAOC3_IMAGE_SHA256 {img3}\nAOC3_INDEX_SHA256 {idx3}\n'
        )
        self.mods = self.tmp / 'mods'
        self.mods.mkdir()

    def write_mods(self, files: dict[str, tuple[bytes, str]], bad_sha: dict[str, str] | None = None,
                   bad_size: dict[str, int] | None = None):
        bad_sha = bad_sha or {}
        bad_size = bad_size or {}
        lines = ['# path\tsize\tsha256\toriginal_sha256']
        for rel, (data, orig) in sorted(files.items()):
            p = self.mods / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
            size = bad_size.get(rel, len(data))
            sha = bad_sha.get(rel, sha256_bytes(data))
            lines.append(f'{rel}\t{size}\t{sha}\t{orig}')
        (self.mods / 'manifest.tsv').write_text('\n'.join(lines) + '\n')

    def run_harness(self, *args, mods_env=None):
        env = {k: v for k, v in os.environ.items()
               if k not in ('TOTK_ROMFS_MODS', 'TOTK_AOC', 'TOTK_GAME_DATA', 'TOTK_ROMFS_PROOF_DIR', 'TOTK_SLOT_OWNER')}
        env.update(
            TOTK_AOC=str(self.aoc_root),
            TOTK_GAME_DATA=str(self.game_data),
            TOTK_ROMFS_PROOF_DIR=str(self.tmp / 'proof'),
        )
        (self.tmp / 'proof').mkdir(exist_ok=True)
        if mods_env is not None:
            env['TOTK_ROMFS_MODS'] = mods_env
        return subprocess.run([str(self.exe), *args], env=env, capture_output=True, text=True, timeout=30)

    def test_overlay_fallback_offsets_and_protected_ns2_files(self):
        fake_conorig_sha = 'a' * 64
        self.write_mods({
            'UI/StockItem/Armor_001_Head.sbitemico': (b'MODDED_LARGER_ICON_PAYLOAD_FOR_ARMOR_001_HEAD', fake_conorig_sha),
            'Pack/Bootup.pack': (b'SMALL', fake_conorig_sha),
            'Model/Armor_001.TexH.sbfres': (b'MODDED_TEXH', '-'),
            'Actor/OnlyInConorig.sbactorpack': (b'ONLY_CONORIG', fake_conorig_sha),
            # Every protected NS2 path below must be ignored on aocup:
            '.nrr/AllDll.Nin_Ounce_NVN2.nrr': (b'EVIL_NRR', '-'),
            '.nro/libPorterDll.Nin_Ounce_NVN2.snro': (b'EVIL_NRO', '-'),
            'System/Rouleau/rouleau_resource-legacy.Nin_Ounce_NVN2.ssarc': (b'EVIL_ROULEAU', '-'),
            'System/AoCUpgradeVersion.txt': (b'9\n', '-'),
            'Pack/Bootup_Graphics.pack': (b'SWITCH1_MAXWELL_SHADERS', fake_conorig_sha),
            'Shader/uking_mat.product.sbfsha': (b'EVIL_SBFSHA', '-'),
            'Shader/custom.sharcb': (b'EVIL_SHARCB', '-'),
        })
        res = self.run_harness('overlay', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('PASS: overlay', res.stdout)
        self.assertIn('aocup overlay: 3 files from', res.stderr)
        self.assertIn('(7 protected skipped)', res.stderr)
        self.assertIn('skipping protected NS2 file Pack/Bootup_Graphics.pack', res.stderr)
        self.assertIn('skipping protected NS2 file .nro/libPorterDll.Nin_Ounce_NVN2.snro', res.stderr)

    def test_missing_or_disabled_manifest_falls_back_cleanly(self):
        for mods_env in (None, '', '0', str(self.tmp / 'nonexistent-mods')):
            with self.subTest(mods_env=mods_env):
                res = self.run_harness('disabled', mods_env=mods_env)
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertIn('PASS: disabled', res.stdout)

    def test_bad_sha256_stops_mount(self):
        self.write_mods(
            {'Pack/Bootup.pack': (b'MODDED', 'b' * 64)},
            bad_sha={'Pack/Bootup.pack': '0' * 64},
        )
        res = self.run_harness('expect-mount-fail', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('FAIL_MSG:RomFS overlay integrity mismatch: Pack/Bootup.pack', res.stdout)

    def test_bad_size_stops_mount(self):
        self.write_mods(
            {'Pack/Bootup.pack': (b'MODDED', 'b' * 64)},
            bad_size={'Pack/Bootup.pack': 999},
        )
        res = self.run_harness('expect-mount-fail', mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('FAIL_MSG:RomFS overlay file missing or wrong size:', res.stdout)

    def test_tampering_after_mount_stops_open(self):
        self.write_mods({'Pack/Bootup.pack': (b'MODDED', 'b' * 64)})
        res = self.run_harness('tamper-after-mount', str(self.mods / 'Pack/Bootup.pack'), mods_env=str(self.mods))
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn('FAIL_MSG:aocup overlay file changed while the game ran', res.stdout)


class Bw2CharactersAndBuilderMods(unittest.TestCase):
    """Commit 2: Characters/Models tab (GameBanana 6386), Builder Mods page, and aocup: RSTB/SARC merge for bw2."""

    @unittest.skipUnless(sys.platform == 'darwin', 'clang required')
    def test_settings_game_enables_gamebanana_6386_for_botw2(self):
        cc = shutil.which('clang')
        if not cc:
            self.skipTest('clang is required')
        src = (
            '#define SETTINGS_GAME_PART 1\n'
            '#include "game_version.h"\n'
            '/* check macros directly without AppKit */\n'
        )
        # Preprocess settings_game.h up to SETTINGS_HAS_AA_ROWS to verify the exact macro definitions for GAME_BOTW2.
        hdr = (RUNTIME / 'settings_game.h').read_text()
        part1_macros = hdr[:hdr.index('#include "totk_fps_limit.h"')]
        check = (
            src + part1_macros + '\n#endif\n' +
            '#if !defined(SETTINGS_HAS_CHARACTERS) || SETTINGS_HAS_CHARACTERS != 1\n'
            '#error "SETTINGS_HAS_CHARACTERS must be 1 for GAME_BOTW2"\n#endif\n'
            '#if SETTINGS_GAMEBANANA_GAME != 6386 || SETTINGS_GAMEBANANA_CHARACTERS != 10051 || SETTINGS_GAMEBANANA_MODELS != 10047\n'
            '#error "GameBanana 6386 IDs mismatch for GAME_BOTW2"\n#endif\n'
            'int ok = 1;\n'
        )
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / 'check_macros.c'
            p.write_text(check)
            res = subprocess.run(
                [cc, '-fsyntax-only', '-std=c11', '-Wall', '-Wextra', '-Werror',
                 '-DGAME_TOTK_RT=1', '-DGAME_BOTW2=1', '-DGAME_NS2=1',
                 f'-I{RUNTIME}', str(p)],
                capture_output=True, text=True, timeout=30,
            )
            self.assertEqual(res.returncode, 0, res.stderr)

    def test_builder_catalog_and_routing_for_bw2(self):
        self.assertIn('mods', games.PAGES['bw2'])
        self.assertEqual(controller_mods.LATEST['bw2'], 'bw2')
        self.assertIn('bw2', make_mod_manifest.APP_VERSIONS)
        self.assertNotIn('bw2', make_mod_manifest.VERSIONS)
        self.assertEqual(mod_library.TITLE_IDS['bw2'], '01007EF00011E000')
        self.assertTrue(mod_botw.supported('bw2'))
        self.assertTrue(mod_tools.spelling_fixed('bw2'))
        with tempfile.TemporaryDirectory() as home, patch.dict(os.environ, HOME=home):
            want = Path(home) / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
            self.assertEqual(mod_folder.mods_folder('bw2'), want)
            self.assertTrue(mod_tools.supported(ROOT, games.BW2, 'bw2'))

    def _make_bw2_app(self, root: Path) -> Path:
        app = root / 'Breath of the Wild NS2.app'
        (app / 'Contents').mkdir(parents=True)
        (app / 'Contents/Info.plist').write_bytes(plistlib.dumps({'CFBundleIdentifier': 'org.macnativegames.botw2'}))

        # Switch 1 base RSTB (conorig:) vs Switch 2 upgraded RSTB (aocup:) with NS2-only .TexH.bfres & grown entries.
        sword_path = 'Actor/Pack/Weapon_Sword_001.bactorpack'
        texh_path = 'Model/Armor_001.TexH.bfres'
        upgraded_path = 'Pack/Bootup.pack'
        romfs_rstb = F.Rstb(crcs={}, names={})
        romfs_rstb.set(sword_path, 1000)
        romfs_rstb.set(upgraded_path, 2000)

        aocup_rstb = F.Rstb(crcs={}, names={})
        aocup_rstb.set(sword_path, 1000)
        aocup_rstb.set(upgraded_path, 5000)       # larger on NS2
        aocup_rstb.set(texh_path, 1234567)        # NS2-only .TexH.bfres entry

        romfs_titlebg = F.sarc_write(F.Sarc({'Model/Link.Tex.sbfres': b'sw1_link_tex', 'Effect/A.sesetlist': b'sw1_eff'},
                                            {'Model/Link.Tex.sbfres': 4, 'Effect/A.sesetlist': 4}))
        aocup_titlebg = F.sarc_write(F.Sarc({
            'Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc': b'NS2_TERA_NVN2',
            'Effect/A.sesetlist': b'ns2_eff',
        }, {'Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc': 4, 'Effect/A.sesetlist': 4}))

        romfs_files = {
            'Actor/Pack/Weapon_Sword_001.sbactorpack': F.yaz0_compress(b'orig_sword_100'),
            'Pack/TitleBG.pack': romfs_titlebg,
            'Pack/Bootup_Graphics.pack': b'SW1_MAXWELL_GRAPHICS_PACK',
            mod_botw.RSTB_PATH: F.yaz0_compress(F.rstb_write(romfs_rstb)),
        }
        aocup_files = {
            'Model/Armor_001.TexH.sbfres': b'NS2_HIGHRES_TEX',
            'Pack/TitleBG.pack': aocup_titlebg,
            'Pack/Bootup_Graphics.pack': b'NS2_NVN2_GRAPHICS_PACK',
            mod_botw.RSTB_PATH: F.yaz0_compress(F.rstb_write(aocup_rstb)),
        }
        make_volume(app / 'Contents/Resources/totk/extracted/bw2/romfs', romfs_files)
        make_volume(app / 'Contents/Resources/totk/extracted/bw2/aoc/3', aocup_files)
        return app

    def test_bw2_mods_tab_preserves_aocup_rstb_sarc_and_blocks_protected_ns2(self):
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp)

        # Build a Switch 1 character/weapon mod with:
        # - wrong-case path (actor/pack/weapon_sword_001.sbactorpack) larger than original
        # - Switch 1 Pack/TitleBG.pack adding a modded skin file
        # - Switch 1 RSTB (missing NS2 .TexH.bfres and shrinking upgraded_path)
        # - Protected Pack/Bootup_Graphics.pack (must be skipped)
        # - exefs code patch (must be marked not_for_game)
        mod_src = tmp / 'mods_in/LinkSkin'
        (mod_src / 'romfs/actor/pack').mkdir(parents=True)
        (mod_src / 'romfs/actor/pack/weapon_sword_001.sbactorpack').write_bytes(F.yaz0_compress(b'modded_sword_' * 40))
        mod_titlebg = F.sarc_write(F.Sarc({'Model/Link.sbfres': b'MODDED_LINK_MODEL'}, {'Model/Link.sbfres': 4}))
        (mod_src / 'romfs/Pack').mkdir(parents=True)
        (mod_src / 'romfs/Pack/TitleBG.pack').write_bytes(mod_titlebg)
        (mod_src / 'romfs/Pack/Bootup_Graphics.pack').write_bytes(b'BAD_SWITCH1_SHADER_PACK')
        sw1_mod_rstb = F.Rstb(crcs={}, names={})
        sw1_mod_rstb.set('Actor/Pack/Weapon_Sword_001.bactorpack', 8888)
        sw1_mod_rstb.set('Pack/Bootup.pack', 1500)   # smaller than NS2's 5000: must NEVER shrink NS2's entry
        (mod_src / 'romfs/System/Resource').mkdir(parents=True)
        (mod_src / 'romfs' / mod_botw.RSTB_PATH).write_bytes(F.yaz0_compress(F.rstb_write(sw1_mod_rstb)))
        (mod_src / 'exefs').mkdir(parents=True)
        (mod_src / 'exefs/main-1.9.0.pchtxt').write_text('@nsobid-00\n')

        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(mod_src)}, home=home)
            self.assertTrue(added['ok'], added)
            self.assertTrue(added['result']['status']['ok'], added)
            [mod] = added['result']['mods']
            self.assertTrue(mod['valid'], mod)
            self.assertIsNone(mod['code'])   # not_for_game on bw2

            enabled = tabs.call('mods', 'enable', app, {'mod': mod['id'], 'on': True}, home=home)
            self.assertTrue(enabled['ok'], enabled)
            applied = tabs.call('mods', 'apply', app, {}, home=home)
            self.assertTrue(applied['ok'] and applied['result']['ok'], applied)

        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        self.assertTrue((load / 'manifest.tsv').is_file())
        self.assertFalse((home / 'Library/Application Support/MacNativeGames/TOTK').exists())
        self.assertFalse((home / 'Library/Application Support/MacNativeGames/BotW').exists())

        # Protected NS2 shader pack must not be written into the load folder.
        self.assertFalse((load / 'Pack/Bootup_Graphics.pack').exists())

        # Merged Pack/TitleBG.pack must preserve aocup:'s Nin_Ounce_NVN2 terrain resource AND carry the mod's file.
        merged_titlebg = F.sarc_read((load / 'Pack/TitleBG.pack').read_bytes())
        self.assertEqual(merged_titlebg.files['Terrain/System/tera_resource.Nin_Ounce_NVN2.release.ssarc'], b'NS2_TERA_NVN2')
        self.assertEqual(merged_titlebg.files['Model/Link.sbfres'], b'MODDED_LINK_MODEL')

        # Merged RSTB must start from aocup:'s table: NS2 .TexH.bfres preserved, upgraded_path not shrunk, sword grown.
        merged_rstb = F.rstb_read((load / mod_botw.RSTB_PATH).read_bytes())
        self.assertEqual(merged_rstb.get('Model/Armor_001.TexH.bfres'), 1234567)
        self.assertEqual(merged_rstb.get('Pack/Bootup.pack'), 5000)
        self.assertGreaterEqual(merged_rstb.get('Actor/Pack/Weapon_Sword_001.bactorpack'), 8888)

    def test_bw2_bnp_package_merges_over_aocup_rstb(self):
        tmp = Path(tempfile.mkdtemp()).resolve()
        self.addCleanup(shutil.rmtree, tmp)
        home = tmp / 'home'
        app = self._make_bw2_app(tmp)

        bnp = tmp / 'Linkle.bnp'
        with zipfile.ZipFile(bnp, 'w') as z:
            z.writestr('info.json', json.dumps({'name': 'Linkle', 'platform': 'switch'}))
            z.writestr('01007EF00011E000/romfs/Actor/Pack/Weapon_Sword_001.sbactorpack', F.yaz0_compress(b'bnp_sword_' * 30))
            z.writestr('logs/rstb.json', json.dumps({'Actor/Pack/Weapon_Sword_001.bactorpack': 7777}))

        with patch.dict(os.environ, MNG_LANG='en'):
            added = tabs.call('mods', 'add', app, {'path': str(bnp)}, home=home)
            self.assertTrue(added['ok'] and added['result']['status']['ok'], added)
            [mod] = added['result']['mods']
            self.assertTrue(mod['valid'], mod)
            self.assertTrue(tabs.call('mods', 'enable', app, {'mod': mod['id'], 'on': True}, home=home)['ok'])
            applied = tabs.call('mods', 'apply', app, {}, home=home)
            self.assertTrue(applied['ok'] and applied['result']['ok'], applied)

        load = home / 'Library/Application Support/MacNativeGames/BotW2/mods/bw2'
        merged_rstb = F.rstb_read((load / mod_botw.RSTB_PATH).read_bytes())
        self.assertEqual(merged_rstb.get('Model/Armor_001.TexH.bfres'), 1234567)
        self.assertEqual(merged_rstb.get('Pack/Bootup.pack'), 5000)
        self.assertGreaterEqual(merged_rstb.get('Actor/Pack/Weapon_Sword_001.bactorpack'), 7777)


if __name__ == '__main__':
    unittest.main()
