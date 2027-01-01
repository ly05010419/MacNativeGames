"""Archived mesh rows skip shader loading and Metal pipeline construction in warm_fill_archive().

Before this change, warm_fill_pending() passed every M (mesh) row straight through to warm_load_rows() and
mtk_fill_row(), which opened every archived app:m...-8.metalarchive file and built all 564 OOT mesh pipelines
from scratch only to discard them on every launch (12.4 s uncontended, up to 90 s under USB SSD contention).

These tests verify:
  1. mtk_row_archive_key_fast() matches mtk_archive_key() byte-for-byte for non-HDR mesh rows (with and without
     task shaders, packed and unpacked variants), and returns nil for PSO_HDR / diagnostic / malformed rows so
     callers fail closed to mtk_fill_row().
  2. warm_fill_archive() filters archived M rows before warm_load_rows() when !g_par_recheck, and skips waking
     worker threads on empty blocks.
  3. mtk_fill_row() still checks g_par_have before mtk_build() for rows that defer to shader inspection (PSO_HDR),
     while g_par_recheck continues to validate every row against the archive.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
SHARED_NVN = ROOT / 'shared/third_party/d2r_gfx/gfx/nvn'


def extract_function(source: str, signature: str) -> str:
    start = source.index(signature)
    brace = source.index('{', start)
    depth = 0
    for i in range(brace, len(source)):
        if source[i] == '{':
            depth += 1
        elif source[i] == '}':
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError(f'unterminated function: {signature}')


class MeshArchiveSkipTest(unittest.TestCase):
    def test_fast_key_matches_mtk_archive_key_in_compiled_probe(self):
        mtk_src = (NVN / 'nvn_mesh_tasks.inc').read_text()
        archive_fn = extract_function(mtk_src, 'static NSString *mtk_archive_key(')
        fast_fn = extract_function(mtk_src, 'static NSString *mtk_row_archive_key_fast(')

        probe_src = f"""
#import <Foundation/Foundation.h>
#import <CommonCrypto/CommonDigest.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {{ char key[80]; int stage; }} NvShader;
#include "nvn_pso_skey.h"

typedef struct {{ pso_key p; const void *task; uint64_t variant; }} mtk_pso_key;

static int g_mtk_geometry = 0;
static int g_empty_export = 0;
static int g_trans_mode = 0;
static int g_umul_diag = 0;
static int g_pack_on = 1;
static int mtk_empty_export_on(void) {{ return g_empty_export; }}
static int mtk_translation_mode(void) {{ return g_trans_mode; }}
static int oot_umul_diagnostic_on(void) {{ return g_umul_diag; }}
static int mtk_pack_on(void) {{ return g_pack_on; }}

static NSString *par_hash(const void *bytes, size_t n) {{
    uint8_t digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(bytes, (CC_LONG)n, digest);
    NSMutableString *out = [NSMutableString string];
    for (int i = 0; i < 20; ++i) [out appendFormat:@"%02x", digest[i]];
    return out;
}}

{archive_fn}

{fast_fn}

static int checks = 0, failures = 0;
static void expect(BOOL ok, const char *why) {{
    checks++;
    if (!ok) {{ failures++; fprintf(stderr, "FAIL: %s\\n", why); }}
}}

static NSString *skey_hex(const pso_skey *sk) {{
    char text[sizeof(*sk) * 2 + 1];
    pso_skey_hex(sk, text);
    return @(text);
}}

int main(void) {{ @autoreleasepool {{
    NvShader ms = {{0}}, fs = {{0}}, ts = {{0}};
    strcpy(ms.key, "0c1ffecd02018fb038a52f915df1b9ad5d3bfd409438e1b44ea2e0af93-1234567890ab_b");
    ms.stage = 4;
    strcpy(fs.key, "aa11bb22cc33dd44ee55ff6677889900aabbccddeeff00112233445566-abcdef012345_b");
    fs.stage = 1;
    strcpy(ts.key, "99887766554433221100ffeeddccbbaa99887766554433221100ffeedd-0123456789ab_b");
    ts.stage = 3;

    mtk_pso_key mk = {{0}};
    mk.p.cfmt[0] = 80; mk.p.dfmt = 252; mk.p.samples = 1; mk.p.chmask = 15;
    mk.variant = 4;
    pso_skey sk;
    pso_skey_from(&mk.p, &ms, &fs, 0, NULL, &sk);
    NSString *hex = skey_hex(&sk);

    // 1. Packed mesh without task shader
    NSString *k1 = mtk_archive_key(NULL, &ms, &fs, &mk);
    NSString *f1 = mtk_row_archive_key_fast(@[@"M", @"-", hex]);
    expect(k1 != nil && [k1 isEqualToString:f1], "packed mesh without task matches mtk_archive_key");

    // 2. Packed mesh with task shader
    NSString *k2 = mtk_archive_key(&ts, &ms, &fs, &mk);
    NSString *f2 = mtk_row_archive_key_fast(@[@"M", @(ts.key), hex]);
    expect(k2 != nil && [k2 isEqualToString:f2], "packed mesh with task matches mtk_archive_key");

    // 3. Unpacked mesh (mtk_pack_on = 0 -> variant = 0)
    g_pack_on = 0; mk.variant = 0;
    NSString *k3 = mtk_archive_key(NULL, &ms, &fs, &mk);
    NSString *f3 = mtk_row_archive_key_fast(@[@"M", @"-", hex]);
    expect(k3 != nil && [k3 isEqualToString:f3], "unpacked mesh matches mtk_archive_key");
    g_pack_on = 1; mk.variant = 4;

    // 4. Mesh without fragment shader (depth-only)
    pso_skey sk_nofs;
    pso_skey_from(&mk.p, &ms, NULL, 0, NULL, &sk_nofs);
    NSString *k4 = mtk_archive_key(NULL, &ms, NULL, &mk);
    NSString *f4 = mtk_row_archive_key_fast(@[@"M", @"-", skey_hex(&sk_nofs)]);
    expect(k4 != nil && [k4 isEqualToString:f4], "depth-only mesh matches mtk_archive_key");

    // 5. PSO_HDR defers to mtk_fill_row (returns nil)
    mtk_pso_key hdr = mk; hdr.p.a2c |= PSO_HDR;
    pso_skey sk_hdr; pso_skey_from(&hdr.p, &ms, &fs, 0, NULL, &sk_hdr);
    expect(mtk_row_archive_key_fast(@[@"M", @"-", skey_hex(&sk_hdr)]) == nil, "PSO_HDR defers to mtk_fill_row");

    // 6. Diagnostic modes & TOTK_MESH_SRC_DUMP defer (return nil)
    setenv("TOTK_MESH_SRC_DUMP", "/tmp/mesh-dump", 1);
    expect(mtk_row_archive_key_fast(@[@"M", @"-", hex]) == nil, "TOTK_MESH_SRC_DUMP returns nil");
    unsetenv("TOTK_MESH_SRC_DUMP");
    g_mtk_geometry = 1;
    expect(mtk_row_archive_key_fast(@[@"M", @"-", hex]) == nil, "g_mtk_geometry returns nil");
    g_mtk_geometry = 0; g_empty_export = 1;
    expect(mtk_row_archive_key_fast(@[@"M", @"-", hex]) == nil, "empty_export returns nil");
    g_empty_export = 0; g_trans_mode = 1;
    expect(mtk_row_archive_key_fast(@[@"M", @"-", hex]) == nil, "translation_mode returns nil");
    g_trans_mode = 0; g_umul_diag = 1;
    expect(mtk_row_archive_key_fast(@[@"M", @"-", hex]) == nil, "umul_diagnostic returns nil");
    g_umul_diag = 0;

    // 7. Malformed rows return nil
    expect(mtk_row_archive_key_fast(@[@"R", @"-", hex]) == nil, "non-M row returns nil");
    expect(mtk_row_archive_key_fast(@[@"M", @"", hex]) == nil, "empty task returns nil");
    expect(mtk_row_archive_key_fast(@[@"M", @"-", @"deadbeef"]) == nil, "bad hex returns nil");

    printf("checked %d, failed %d\\n", checks, failures);
    return failures ? 1 : 0;
}} }}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src_path = Path(tmp) / 'probe.m'
            bin_path = Path(tmp) / 'probe'
            src_path.write_text(probe_src)
            cmd = [
                'clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror',
                '-I', str(NVN), '-I', str(SHARED_NVN), '-I', str(NVN / 'include'),
                str(src_path), '-framework', 'Foundation', '-o', str(bin_path),
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, f'compile failed:\n{comp.stderr}')
            run = subprocess.run([str(bin_path)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, f'probe failed:\n{run.stdout}\n{run.stderr}')

    def test_warm_fill_archive_and_mtk_fill_row_guard_order(self):
        mtl = (NVN / 'nvn_mtl.m').read_text()
        fill = extract_function(mtl, 'static void warm_fill_archive(')
        self.assertLess(fill.index('block = warm_fill_pending('), fill.index('mtk_row_archive_key_fast('))
        self.assertLess(fill.index('mtk_row_archive_key_fast('), fill.index('warm_load_rows(block, dict)'))
        self.assertIn('if (!g_par_recheck && block.count)', fill)
        self.assertIn('if (mk && par_have(mk))', fill)
        self.assertIn('hits++;', fill)
        self.assertIn('if (keep) [keep addObject:line];', fill)
        self.assertIn('if (keep) block = keep;', fill)
        self.assertLess(fill.index('if (!block.count)'), fill.index('else if (workers > 1)'))

        mtk = (NVN / 'nvn_mesh_tasks.inc').read_text()
        row = extract_function(mtk, 'static int mtk_fill_row(')
        self.assertLess(row.index('if(!g_par_recheck&&!(dump&&*dump)){'), row.index('mtk_build('))
        self.assertIn('getenv("TOTK_MESH_SRC_DUMP")', row)
        self.assertIn('[g_par_have containsObject:akey]', row)
        self.assertIn('if(have)return 2;', row)


if __name__ == '__main__':
    unittest.main()
