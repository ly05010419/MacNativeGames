"""A pipeline the App's lists hold leaves nothing in the contribution file when the game makes it in play (2026-12-31).

With the memory saver (nvn_warm_resident.h) the App list's pipelines are made at their first draw. Naming their shaders as
another player's build does wrote each one's bind state (a V row) before the lists were looked at: a Tears of the Kingdom
NS2 session left 151 V rows and no pipeline row. The probe is the runtime's own code (pso_contrib_send ..
pso_contribute_compute of nvn_mtl.m) with a stand-in for the translator's names.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
NVN = ROOT / 'games/totk/third_party/d2r_gfx/gfx/nvn'
SOURCE = (NVN / 'nvn_mtl.m').read_text(encoding='utf-8')

BEFORE = r'''
#import <Foundation/Foundation.h>
#include "totk_shader_contrib.h"
typedef struct { char vs[80], fs[80]; uint8_t state[8]; } pso_skey;
static void pso_skey_hex(const pso_skey *k, char *out) { for (size_t i = 0; i < sizeof *k; i++) sprintf(out + 2 * i, "%02x", ((const uint8_t *)k)[i]); }
static NSString *seen_key_str(NSString *line) { return line; }
static NSString *g_shmap_path;
static dispatch_queue_t pso_contrib_queue(void) { static dispatch_queue_t q; if (!q) q = dispatch_queue_create("probe", DISPATCH_QUEUE_SERIAL); return q; }
/* a variant this Mac named "<shader>-mine_b" is "<shader>-list_b" everywhere else */
static NSString *totk_rt_portable_name(NSString *name) { return [name stringByReplacingOccurrencesOfString:@"-mine_b" withString:@"-list_b"]; }
static NSString *totk_rt_portable_variant(NSString *name) { if ([name hasSuffix:@"-mine_b"]) printf("V %s\n", name.UTF8String); return totk_rt_portable_name(name); }
static void totk_rt_contrib_line(NSString *line) { printf("%c\n", [line characterAtIndex:0]); }
static NSMutableSet *g_pso_shipped;
'''
AFTER = r'''
static pso_skey key(const char *vs, const char *fs) { pso_skey k; memset(&k, 0, sizeof k); strcpy(k.vs, vs); strcpy(k.fs, fs); return k; }
static NSString *hex(pso_skey k) { char h[sizeof k * 2 + 1]; pso_skey_hex(&k, h); return @(h); }
int main(int argc, char **argv) { @autoreleasepool {
    (void)argc; g_shmap_path = [@(argv[1]) stringByAppendingPathComponent:@"shmap"];
    NSString *list = [NSString stringWithFormat:@"# list\nR\t%@\nR\t%@\nM\ttask-list_b\t%@\nC\tcs-list_b\n",
                      hex(key("local-mine_b", "a_b")), hex(key("named-list_b", "a_b")), hex(key("mesh-list_b", "a_b"))];
    [list writeToFile:[@(argv[1]) stringByAppendingPathComponent:@"pso_list.tsv"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
    pso_skey k;
#define SECTION(name) dispatch_sync(pso_contrib_queue(), ^{ puts("== " name); })
    SECTION("listed");
    k = key("local-mine_b", "a_b"); pso_contribute(&k, nil, nil);      // listed under this build's name
    k = key("named-mine_b", "a_b"); pso_contribute(&k, nil, nil);      // listed under the name other builds give it
    k = key("mesh-mine_b", "a_b"); pso_contribute_mesh("task-mine_b", &k);
    pso_contribute_compute("cs-mine_b");
    SECTION("new");
    k = key("new-mine_b", "new-mine_b"); pso_contribute(&k, @"-\t-", nil);
    SECTION("again");
    pso_contribute(&k, @"-\t-", nil);
    SECTION("new mesh");
    k = key("newmesh-mine_b", "a_b"); pso_contribute_mesh("newtask-mine_b", &k);
    SECTION("new compute");
    pso_contribute_compute("newcs-mine_b");
    SECTION("listed, a new tile read");
    k = key("local-mine_b", "a_b"); pso_contribute(&k, nil, @"0:1;");
    SECTION("end");
} return 0; }
'''


@unittest.skipUnless(sys.platform == 'darwin' and shutil.which('xcrun'), 'requires macOS Foundation')
class ListedPipelines(unittest.TestCase):
    def test_only_a_new_pipeline_writes_its_bind_states(self):
        code = SOURCE[SOURCE.index('static void pso_contrib_send('):SOURCE.index('/* Diagnostic TOTK_PSO_TRACE=<file>')]
        with tempfile.TemporaryDirectory() as tmp:
            source, binary = Path(tmp) / 'probe.m', Path(tmp) / 'probe'
            source.write_text(BEFORE + code + AFTER, encoding='utf-8')
            built = subprocess.run(['xcrun', 'clang', '-fobjc-arc', '-Wno-unused-function', f'-I{NVN}', str(source),
                                    '-framework', 'Foundation', '-o', str(binary)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[-2000:])
            run = subprocess.run([str(binary), tmp], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stderr)
        wrote = {}
        for line in run.stdout.splitlines():
            if line.startswith('== '): rows = wrote.setdefault(line[3:], [])
            else: rows.append(line)
        self.assertEqual(wrote['listed'], [])
        self.assertEqual(wrote['new'], ['V new-mine_b', 'V new-mine_b', 'R', 'B'])   # the file takes a row once (totk_contrib_add_line)
        self.assertEqual(wrote['again'], [])
        self.assertEqual(wrote['new mesh'], ['V newmesh-mine_b', 'V newtask-mine_b', 'M'])
        self.assertEqual(wrote['new compute'], ['V newcs-mine_b', 'C'])
        self.assertEqual(wrote['listed, a new tile read'], ['V local-mine_b', 'T'])


if __name__ == '__main__':
    unittest.main()
